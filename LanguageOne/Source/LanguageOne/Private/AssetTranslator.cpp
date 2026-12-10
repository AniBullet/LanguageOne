// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetTranslator.h"
#include "AssetTranslatorUI.h"
#include "LanguageOneSettings.h"
#include "LanguageOneCompatibility.h"
#include "CommentTranslator.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
// IStringTableEditor 接口用于刷新 StringTable 编辑器
#include "IStringTableEditor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/DataTable.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/Button.h"
#include "Components/EditableText.h"
#include "Components/EditableTextBox.h"
#include "Components/MultiLineEditableText.h"
#include "Components/MultiLineEditableTextBox.h"
#include "Components/RichTextBlock.h"
#include "Engine/Blueprint.h"
#include "EdGraphSchema_K2.h"
#include "K2Node.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "FileHelpers.h" // 包含 UEditorLoadingAndSavingUtils

// StringTable 条目元数据中保存纯原文的键（用于还原、清除和切换显示）
/** True while RestoreAsset runs: translators only restore translated text and send no translation requests. */
static bool bRestoreOnly = false;

static FName GetOriginalTextMetaDataId()
{
	static const FName MetaDataId(TEXT("LanguageOne_OriginalText"));
	return MetaDataId;
}

// 辅助函数：从已翻译文本中提取原文
// 支持多种格式：
// 1. 新格式（译文在下，默认）: "标记开始原文标记结束\n---\n译文"
// 2. 新格式（译文在上）: "译文\n---\n标记开始原文标记结束"
// 3. 旧格式: "Translated\n---\nOriginal"（兼容）
static FString StripExistingTranslation(const FString& Text, const FString& ReferenceOriginal = FString())
{
	if (Text.IsEmpty())
	{
		return Text;
	}
	
	// 检查是否有零宽字符隐藏标记（新格式）
	// U+200B = Zero Width Space (ZWSP)
	// U+200C = Zero Width Non-Joiner (ZWNJ) - 标记原文开始
	// U+200D = Zero Width Joiner (ZWJ) - 标记原文结束
	const TCHAR HiddenStartMarker[] = { 0x200B, 0x200C, 0 }; // ZWSP + ZWNJ
	const TCHAR HiddenEndMarker[] = { 0x200B, 0x200D, 0 };   // ZWSP + ZWJ
	const FString HiddenStart(HiddenStartMarker);
	const FString HiddenEnd(HiddenEndMarker);
	
	// 优先从隐藏标记中提取原文（隐藏标记中总是原文）
	int32 StartPos = Text.Find(HiddenStart, ESearchCase::CaseSensitive);
	
	if (StartPos != INDEX_NONE && StartPos >= 0)
	{
		// 从开始标记之后查找结束标记
		int32 SearchStartPos = StartPos + HiddenStart.Len();
		int32 EndPos = Text.Find(HiddenEnd, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchStartPos);
		
		if (EndPos != INDEX_NONE && EndPos > StartPos)
		{
			// 提取隐藏的原文（在标记之间的内容）
			// 重要：只提取标记之间的内容，不做额外清理
			// 因为标记之间的内容就是用户的原文，可能本身就包含零宽字符
			int32 OriginalStart = StartPos + HiddenStart.Len();
			int32 OriginalLen = EndPos - OriginalStart;
			
			if (OriginalLen >= 0) // 允许空字符串
			{
				FString OriginalText = Text.Mid(OriginalStart, OriginalLen);
				
				UE_LOG(LogTemp, VeryVerbose, TEXT("StripExistingTranslation: Extracted from hidden markers: '%s'"), *OriginalText);
				return OriginalText;
			}
		}
	}
	
	// 检查是否有 --- 分隔符
	const FString Separator = TEXT("\n---\n");
	if (Text.Contains(Separator))
	{
		FString Left, Right;
		if (Text.Split(Separator, &Left, &Right))
		{
			// 从左边或右边提取原文
			// 需要判断哪边包含隐藏标记
			bool bLeftHasMarker = Left.Contains(HiddenStart) && Left.Contains(HiddenEnd);
			bool bRightHasMarker = Right.Contains(HiddenStart) && Right.Contains(HiddenEnd);
			
			FString OriginalText;
			if (bLeftHasMarker)
			{
				// 左边有标记，说明原文在左边（格式：​‌原文​‍\n---\n译文）
				int32 LeftStartPos = Left.Find(HiddenStart, ESearchCase::CaseSensitive);
				int32 LeftEndPos = Left.Find(HiddenEnd, ESearchCase::CaseSensitive, ESearchDir::FromStart, LeftStartPos + HiddenStart.Len());
				if (LeftStartPos != INDEX_NONE && LeftEndPos != INDEX_NONE)
				{
					int32 OrigStart = LeftStartPos + HiddenStart.Len();
					OriginalText = Left.Mid(OrigStart, LeftEndPos - OrigStart);
				}
			}
			else if (bRightHasMarker)
			{
				// 右边有标记，说明原文在右边（格式：译文\n---\n​‌原文​‍）
				int32 RightStartPos = Right.Find(HiddenStart, ESearchCase::CaseSensitive);
				int32 RightEndPos = Right.Find(HiddenEnd, ESearchCase::CaseSensitive, ESearchDir::FromStart, RightStartPos + HiddenStart.Len());
				if (RightStartPos != INDEX_NONE && RightEndPos != INDEX_NONE)
				{
					int32 OrigStart = RightStartPos + HiddenStart.Len();
					OriginalText = Right.Mid(OrigStart, RightEndPos - OrigStart);
				}
			}
			else
			{
				const FString TrimmedReference = ReferenceOriginal.TrimStartAndEnd();
				if (!TrimmedReference.IsEmpty())
				{
					if (Left.TrimStartAndEnd().Equals(TrimmedReference))
					{
						return TrimmedReference;
					}
					if (Right.TrimStartAndEnd().Equals(TrimmedReference))
					{
						return TrimmedReference;
					}
				}

				// 没有标记，也没有对得上的参考原文，根据设置判断
				const ULanguageOneSettings* Settings = GetDefault<ULanguageOneSettings>();
				if (Settings->bTranslationAboveOriginal)
				{
					// 译文在上方：译文\n---\n原文
					// 原文在右边
					OriginalText = Right.TrimStartAndEnd();
				}
				else
				{
					// 译文在下方（默认）：原文\n---\n译文
					// 原文在左边
					OriginalText = Left.TrimStartAndEnd();
				}
			}
			
			if (!OriginalText.IsEmpty())
			{
				UE_LOG(LogTemp, VeryVerbose, TEXT("StripExistingTranslation: Extracted from separator: '%s'"), *OriginalText);
				return OriginalText;
			}
		}
	}
	
	// 如果没有找到任何翻译标记，返回原文本（不做任何修改）
	// 重要：不清理零宽字符，因为用户原文可能本身就包含这些字符
	UE_LOG(LogTemp, VeryVerbose, TEXT("StripExistingTranslation: No translation markers, returning original: '%s'"), *Text);
	return Text;
}

// 辅助函数：检查文本是否已经包含翻译
// 注意：对于 StringTable，还需要检查元数据中是否有原文
static bool HasTranslation(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return false;
	}
	
	// 检查是否有可见的分隔符
	if (Text.Contains(TEXT("\n---\n")))
	{
		return true;
	}
	
	// 检查是否有隐藏标记（使用零宽字符，用于非 StringTable 资产）
	// U+200B = Zero Width Space (ZWSP)
	// U+200C = Zero Width Non-Joiner (ZWNJ)
	// U+200D = Zero Width Joiner (ZWJ)
	const TCHAR HiddenStartMarker[] = { 0x200B, 0x200C, 0 }; // ZWSP + ZWNJ
	const TCHAR HiddenEndMarker[] = { 0x200B, 0x200D, 0 };   // ZWSP + ZWJ
	const FString HiddenStart(HiddenStartMarker);
	const FString HiddenEnd(HiddenEndMarker);
	
	if (Text.Contains(HiddenStart) && Text.Contains(HiddenEnd))
	{
		// 验证标记的顺序是否正确
		int32 StartPos = Text.Find(HiddenStart, ESearchCase::CaseSensitive);
		if (StartPos != INDEX_NONE)
		{
			int32 EndPos = Text.Find(HiddenEnd, ESearchCase::CaseSensitive, ESearchDir::FromStart, StartPos);
			if (EndPos != INDEX_NONE && EndPos > StartPos)
			{
				return true;
			}
		}
	}
	
	return false;
}

// 辅助函数：安全地刷新 StringTable 编辑器
// 注意：不传入 Key 参数，避免改变编辑器的选中项
static void RefreshStringTableEditor(UStringTable* StringTable, const FString& Key = FString())
{
	if (!StringTable)
	{
		return;
	}

	// 触发 PostEditChange 通知
	StringTable->PostEditChange();
	
	// 尝试使用 IStringTableEditor 接口刷新编辑器
	if (FModuleManager::Get().IsModuleLoaded("StringTableEditor") && GEditor)
	{
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		if (AssetEditorSubsystem)
		{
			IAssetEditorInstance* EditorInstance = AssetEditorSubsystem->FindEditorForAsset(StringTable, false);
			if (EditorInstance)
			{
				// 尝试转换为 IStringTableEditor 接口
				IStringTableEditor* StringTableEditor = static_cast<IStringTableEditor*>(EditorInstance);
				if (StringTableEditor)
				{
					// 使用官方 API 刷新编辑器
					// 传入空字符串可以刷新整个表格而不改变选中项
					StringTableEditor->RefreshStringTableEditor(FString());
				}
			}
		}
	}
}

void FAssetTranslator::TranslateSelectedAssets(const TArray<FAssetData>& SelectedAssets, bool bIsFromEditor)
{
	if (SelectedAssets.Num() == 0)
	{
		if (!bIsFromEditor)
		{
			FAssetTranslatorUI::ShowInfoNotification(TEXT("请先选择要翻译的资产 | Please select assets to translate"));
		}
		return;
	}

	// 统计可翻译资产
	TArray<FAssetData> TranslatableAssets;
	for (const FAssetData& AssetData : SelectedAssets)
	{
		if (CanTranslateAsset(AssetData))
		{
			TranslatableAssets.Add(AssetData);
		}
	}

	if (TranslatableAssets.Num() == 0)
	{
		if (!bIsFromEditor)
		{
			FAssetTranslatorUI::ShowInfoNotification(TEXT("所选资产不支持翻译 | Selected assets cannot be translated"));
		}
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Starting translation for %d assets"), TranslatableAssets.Num());

	if (bIsFromEditor)
	{
		PerformTranslation(TranslatableAssets, true);
	}
	else
	{
		FAssetTranslatorUI::OpenAssetTranslation(TranslatableAssets);
	}
}

bool FAssetTranslator::TranslateAsset(const FAssetData& AssetData, bool bSilent)
{
	UObject* Asset = AssetData.GetAsset();
	if (!Asset || !CanTranslateAsset(AssetData))
	{
		UE_LOG(LogTemp, Warning, TEXT("Cannot translate asset: %s"), *AssetData.AssetName.ToString());
		return false;
	}

	const FString ClassName = LanguageOneAssetDataHelper::GetAssetClassName(AssetData);
	UE_LOG(LogTemp, Log, TEXT("Translating asset: %s (Type: %s)"), *AssetData.AssetName.ToString(), *ClassName);

	if (ClassName.Contains(TEXT("StringTable")))
	{
		TranslateStringTable(Asset, bSilent);
	}
	else if (ClassName.Contains(TEXT("DataTable")))
	{
		TranslateDataTable(Asset, bSilent);
	}
	else if (ClassName.Contains(TEXT("WidgetBlueprint")) || ClassName.Contains(TEXT("UserWidget")))
	{
		TranslateWidgetBlueprint(Asset, bSilent);
	}
	else if (ClassName.Contains(TEXT("Blueprint")))
	{
		TranslateBlueprint(Asset, bSilent);
	}
	else
	{
		TranslateAssetMetadata(Asset, bSilent);
	}
	return true;
}

void FAssetTranslator::PerformTranslation(const TArray<FAssetData>& TranslatableAssets, bool bSilent)
{
	int32 SuccessCount = 0;
	for (const FAssetData& AssetData : TranslatableAssets)
	{
		SuccessCount += TranslateAsset(AssetData, bSilent) ? 1 : 0;
	}
	UE_LOG(LogTemp, Log, TEXT("Asset translation started: %d/%d assets"), SuccessCount, TranslatableAssets.Num());
}

bool FAssetTranslator::CanTranslateAsset(const FAssetData& AssetData)
{
	FString ClassName = LanguageOneAssetDataHelper::GetAssetClassName(AssetData);
	
	// 支持的资产类型
	// Materials, textures and meshes only carry an asset Description tag, which is almost always empty.
	return ClassName.Contains(TEXT("StringTable")) ||
		   ClassName.Contains(TEXT("DataTable")) ||
		   ClassName.Contains(TEXT("Blueprint"));
}

int32 FAssetTranslator::GetTranslatableTextCount(const FAssetData& AssetData)
{
	// 这里可以实现更精确的统计，暂时返回估算值
	return 1;
}

bool FAssetTranslator::HasAssetTranslation(const FAssetData& AssetData)
{
	// 重要：每次调用都重新获取资产，不使用缓存
	UObject* Asset = AssetData.GetAsset();
	if (!Asset)
	{
		return false;
	}

	FString ClassName = LanguageOneAssetDataHelper::GetAssetClassName(AssetData);

	if (ClassName.Contains(TEXT("StringTable")))
	{
		UStringTable* StringTable = Cast<UStringTable>(Asset);
		if (StringTable)
		{
			// 重新获取 StringTable 数据以确保是最新的
			FStringTableConstRef StringTableData = StringTable->GetStringTable();
			TArray<FString> Keys;
			LanguageOneStringTableHelper::EnumerateStringTableKeys(StringTableData, Keys);

			for (const FString& Key : Keys)
			{
				// 每次都重新读取条目内容
				FString Text = LanguageOneStringTableHelper::FindStringTableEntry(StringTableData, Key);
				
				// 关键：只检查文本内容，不检查元数据
				// 这样还原后（文本中没有翻译标记），就会被识别为未翻译
				if (HasTranslation(Text))
				{
					UE_LOG(LogTemp, VeryVerbose, TEXT("HasAssetTranslation: %s key '%s' HAS translation (text contains markers)"), 
						*AssetData.AssetName.ToString(), *Key);
					return true;
				}
				
				// 调试日志：记录没有翻译的情况
				UE_LOG(LogTemp, VeryVerbose, TEXT("HasAssetTranslation: %s key '%s' NO translation (text is clean)"), 
					*AssetData.AssetName.ToString(), *Key);
			}
			
			// 如果所有条目都没有翻译标记，返回 false
			UE_LOG(LogTemp, VeryVerbose, TEXT("HasAssetTranslation: %s - NO translation found in any entry"), 
				*AssetData.AssetName.ToString());
			return false;
		}
	}
	else if (ClassName.Contains(TEXT("DataTable")))
	{
		UDataTable* DataTable = Cast<UDataTable>(Asset);
		if (DataTable)
		{
			TArray<FName> RowNames = DataTable->GetRowNames();
			const UScriptStruct* RowStruct = DataTable->GetRowStruct();
			if (RowStruct)
			{
				for (const FName& RowName : RowNames)
				{
					uint8* RowData = DataTable->FindRowUnchecked(RowName);
					if (RowData)
					{
						for (TFieldIterator<FProperty> It(const_cast<UScriptStruct*>(RowStruct)); It; ++It)
						{
							FProperty* Property = *It;
							if (FTextProperty* TextProperty = CastField<FTextProperty>(Property))
							{
								FText* TextValue = TextProperty->ContainerPtrToValuePtr<FText>(RowData);
								if (TextValue && HasTranslation(TextValue->ToString()))
								{
									return true;
								}
							}
							else if (FStrProperty* StrProperty = CastField<FStrProperty>(Property))
							{
								FString* StrValue = StrProperty->ContainerPtrToValuePtr<FString>(RowData);
								if (StrValue && HasTranslation(*StrValue))
								{
									return true;
								}
							}
						}
					}
				}
			}
		}
	}
	// 其他资产类型的检查类似...
	
	return false;
}

void FAssetTranslator::TranslateStringTable(UObject* Asset, bool bSilent)
{
	UStringTable* StringTable = Cast<UStringTable>(Asset);
	if (!StringTable)
	{
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Translating StringTable: %s"), *StringTable->GetName());

	// 获取 String Table 的所有条目
	FStringTableConstRef StringTableData = StringTable->GetStringTable();
	
	TArray<FString> Keys;
	LanguageOneStringTableHelper::EnumerateStringTableKeys(StringTableData, Keys);

	if (Keys.Num() == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("StringTable is empty: %s"), *StringTable->GetName());
		return;
	}

	// 如果是在编辑器中触发（静默模式），尝试获取选中的条目
	TArray<FString> SelectedKeys = Keys; // 默认翻译全部
	if (bSilent && GEditor)
	{
		// 尝试从 StringTable 编辑器获取选中的条目
		// 注意：IStringTableEditor 接口可能不存在于所有版本，这里只做基本检查
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		if (AssetEditorSubsystem)
		{
			IAssetEditorInstance* EditorInstance = AssetEditorSubsystem->FindEditorForAsset(StringTable, false);
			if (EditorInstance)
			{
				// 注意：IStringTableEditor 可能没有直接获取选中项的方法
				// 目前先翻译全部，后续可以根据需要扩展
				// 如果用户选中了特定条目，可以通过其他方式获取
				UE_LOG(LogTemp, Log, TEXT("StringTable editor found, translating all entries"));
			}
		}
	}

	// 调用翻译条目的函数
	TranslateStringTableEntries(Asset, SelectedKeys, bSilent);
}

void FAssetTranslator::TranslateStringTableEntries(UObject* Asset, const TArray<FString>& SelectedKeys, bool bSilent)
{
	UStringTable* StringTable = Cast<UStringTable>(Asset);
	if (!StringTable || SelectedKeys.Num() == 0)
	{
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Translating %d entries in StringTable: %s"), SelectedKeys.Num(), *StringTable->GetName());

	// 获取 StringTable 数据
	FStringTableConstRef StringTableData = StringTable->GetStringTable();

	// 创建翻译状态追踪
	struct FStringTableTranslationState
	{
		TWeakObjectPtr<UStringTable> StringTable;
		int32 TotalCount;
		int32 CompletedCount;
		int32 SuccessCount;
		TMap<FString, FString> OriginalTexts;
		bool bSilent;
		
		FStringTableTranslationState(UStringTable* InTable, int32 Total, bool InSilent)
			: StringTable(InTable), TotalCount(Total), CompletedCount(0), SuccessCount(0), bSilent(InSilent)
		{}
	};
	
	TSharedPtr<FStringTableTranslationState> State = MakeShared<FStringTableTranslationState>(StringTable, SelectedKeys.Num(), bSilent);

	for (const FString& Key : SelectedKeys)
	{
		// 查找源文本（使用兼容性辅助函数）
		FString SourceText = LanguageOneStringTableHelper::FindStringTableEntry(StringTableData, Key);
		if (SourceText.IsEmpty())
		{
			State->CompletedCount++;
			continue;
		}

		// 关键：提取纯原文（避免重复翻译造成内容叠加）
		// 无论当前文本是否已包含译文，都提取纯原文
		const FString MetaOriginalText = LanguageOneStringTableHelper::GetStringTableEntryMetaData(StringTableData, Key, GetOriginalTextMetaDataId());
		FString CleanSourceText = StripExistingTranslation(SourceText, MetaOriginalText);
		
		// 保存纯原文，用于后续的元数据存储
		State->OriginalTexts.Add(Key, CleanSourceText);

		// 如果是在编辑器中触发（静默模式），且已经有翻译内容，则认为是执行“还原”操作
		// 还原逻辑：直接将提取出的原文设置回去
		if (State->bSilent && HasTranslation(SourceText))
		{
			FScopedTranslationTally::NoteRestored(Key, StripExistingTranslation(SourceText, MetaOriginalText));
			// 重新提取原文（确保正确处理隐藏标记）
			FString RestoredText = StripExistingTranslation(SourceText, MetaOriginalText);
			
			// 修改 String Table（使用兼容性辅助函数）
			State->StringTable.Get()->Modify();
			LanguageOneStringTableHelper::SetStringTableEntry(State->StringTable.Get(), Key, RestoredText);
			
			// 清除元数据中的原文（重要！确保还原后 HasAssetTranslation 返回 false）
			LanguageOneStringTableHelper::RemoveStringTableEntryMetaData(State->StringTable.Get(), Key, GetOriginalTextMetaDataId());
			
			// 刷新 StringTable - 保持实时刷新功能不变！
			RefreshStringTableEditor(State->StringTable.Get());
			
			State->CompletedCount++;
			State->SuccessCount++;
			
			UE_LOG(LogTemp, VeryVerbose, TEXT("Restored StringTable entry %d/%d: %s"), 
				State->CompletedCount, State->TotalCount, *Key);
			continue;
		}

		if (bRestoreOnly)
		{
			State->CompletedCount++;
			continue;
		}

		// 翻译文本
		FScopedTranslationTally::SetNextLocation(Key);
		FCommentTranslator::TranslateText(
			CleanSourceText,
			FOnTranslationComplete::CreateLambda([State, Key](const FString& TranslatedText)
			{
				if (!State->StringTable.IsValid())
				{
					FScopedTranslationTally::MarkReplyNotWritten(TEXT("资产已经不在了，译文没有写入 | The asset is gone; the translation was not written"));
					return;
				}
				
				FString OriginalText = State->OriginalTexts.FindRef(Key);
				const FString NewText = GetDefault<ULanguageOneSettings>()->FormatBilingual(OriginalText, TranslatedText);
				
				// 同时将原文保存到元数据中（用于还原和清除操作）
				LanguageOneStringTableHelper::SetStringTableEntryMetaData(State->StringTable.Get(), Key, GetOriginalTextMetaDataId(), OriginalText);

			// 修改 String Table（使用兼容性辅助函数）
			State->StringTable.Get()->Modify();
			LanguageOneStringTableHelper::SetStringTableEntry(State->StringTable.Get(), Key, NewText);
			
			// 刷新 StringTable - 使用安全的刷新方法（不传 Key，避免改变选中项）
			RefreshStringTableEditor(State->StringTable.Get());
				
				State->CompletedCount++;
				State->SuccessCount++;
				
				UE_LOG(LogTemp, Log, TEXT("Translated StringTable entry %d/%d: %s"), 
					State->CompletedCount, State->TotalCount, *Key);
				
				// 如果是最后一个条目，只在日志输出，不显示弹窗
				if (State->CompletedCount >= State->TotalCount)
				{
					UE_LOG(LogTemp, Log, TEXT("StringTable translation completed: %d/%d success"), State->SuccessCount, State->TotalCount);
				}
			}),
			FOnTranslationError::CreateLambda([State, Key](const FString& ErrorMessage)
			{
				State->CompletedCount++;
				UE_LOG(LogTemp, Error, TEXT("Failed to translate StringTable entry '%s': %s"), *Key, *ErrorMessage);
				
				// 如果是最后一个条目，只在日志输出，不显示弹窗
				if (State->CompletedCount >= State->TotalCount)
				{
					UE_LOG(LogTemp, Log, TEXT("StringTable translation completed with errors: %d/%d success"), State->SuccessCount, State->TotalCount);
				}
			})
		);
	}
}

void FAssetTranslator::TranslateDataTable(UObject* Asset, bool bSilent)
{
	UDataTable* DataTable = Cast<UDataTable>(Asset);
	if (!DataTable)
	{
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Translating DataTable: %s"), *DataTable->GetName());

	// 获取所有行
	TArray<FName> RowNames = DataTable->GetRowNames();
	
	if (RowNames.Num() == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("DataTable is empty: %s"), *DataTable->GetName());
		return;
	}

	int32 TranslatedFieldCount = 0;

	// 遍历每一行
	for (const FName& RowName : RowNames)
	{
		uint8* RowData = DataTable->FindRowUnchecked(RowName);
		if (!RowData)
		{
			continue;
		}

		// 遍历结构体的所有属性
		const UScriptStruct* RowStruct = DataTable->GetRowStruct();
		if (!RowStruct)
		{
			continue;
		}

		for (TFieldIterator<FProperty> It(const_cast<UScriptStruct*>(RowStruct)); It; ++It)
		{
			FProperty* Property = *It;
			
			// 检查是否是文本属性
			if (FTextProperty* TextProperty = CastField<FTextProperty>(Property))
			{
				FText* TextValue = TextProperty->ContainerPtrToValuePtr<FText>(RowData);
				if (TextValue && !TextValue->IsEmpty())
				{
					FString SourceText = TextValue->ToString();

					// 提取原文（避免重复翻译）
					FString CleanSourceText = StripExistingTranslation(SourceText);
					
					// 如果是在编辑器中触发（静默模式），且已经有翻译内容，则认为是执行“还原”操作
					if (bSilent && HasTranslation(SourceText))
					{
						FScopedTranslationTally::NoteRestored(RowName.ToString() + TEXT(".") + TextProperty->GetName(), CleanSourceText);
						// 还原
						DataTable->Modify();
						*TextValue = FText::FromString(CleanSourceText);
						TranslatedFieldCount++;
						UE_LOG(LogTemp, Log, TEXT("Restored DataTable field: %s.%s"), *RowName.ToString(), *TextProperty->GetName());
						continue;
					}

					if (bRestoreOnly)
					{
						continue;
					}

					TranslatedFieldCount++;
					FScopedTranslationTally::SetNextLocation(RowName.ToString() + TEXT(".") + TextProperty->GetName());
					// 翻译文本
					FCommentTranslator::TranslateText(
						CleanSourceText,
						FOnTranslationComplete::CreateLambda([WeakTable = TWeakObjectPtr<UDataTable>(DataTable), RowStruct, RowName, TextProperty, CleanSourceText](const FString& TranslatedText)
						{
							// The table may have been unloaded, reimported or had rows changed while the request was out.
							UDataTable* Table = WeakTable.Get();
							uint8* Row = (Table && Table->GetRowStruct() == RowStruct) ? Table->FindRowUnchecked(RowName) : nullptr;
							if (!Row)
							{
								FScopedTranslationTally::MarkReplyNotWritten(Table
									? TEXT("这一行已经不存在，译文没有写入 | The row no longer exists; the translation was not written")
									: TEXT("资产已经不在了，译文没有写入 | The asset is gone; the translation was not written"));
								return;
							}
							const FString NewText = GetDefault<ULanguageOneSettings>()->FormatBilingual(CleanSourceText, TranslatedText);

							// 修改 DataTable
							Table->Modify();
							FText* TextValue = TextProperty->ContainerPtrToValuePtr<FText>(Row);
							*TextValue = FText::FromString(NewText);
							
							UE_LOG(LogTemp, Log, TEXT("Translated DataTable field: %s.%s"), *RowName.ToString(), *TextProperty->GetName());
						}),
						FOnTranslationError::CreateLambda([RowName](const FString& ErrorMessage)
						{
							UE_LOG(LogTemp, Error, TEXT("Failed to translate DataTable row %s: %s"), *RowName.ToString(), *ErrorMessage);
						})
					);
				}
			}
			else if (FStrProperty* StrProperty = CastField<FStrProperty>(Property))
			{
				// 如果属性名包含 "text", "desc", "content" 等关键字，也尝试翻译
				FString PropertyName = Property->GetName().ToLower();
				if (PropertyName.Contains(TEXT("text")) || 
					PropertyName.Contains(TEXT("desc")) || 
					PropertyName.Contains(TEXT("content")) ||
					PropertyName.Contains(TEXT("comment")) ||
					PropertyName.Contains(TEXT("tooltip")))
				{
					FString* StrValue = StrProperty->ContainerPtrToValuePtr<FString>(RowData);
					if (StrValue && !StrValue->IsEmpty())
					{
						FString SourceText = *StrValue;

						// 提取原文（避免重复翻译）
						FString CleanSourceText = StripExistingTranslation(SourceText);
						
						// 如果是在编辑器中触发（静默模式），且已经有翻译内容，则认为是执行“还原”操作
						if (bSilent && HasTranslation(SourceText))
						{
							FScopedTranslationTally::NoteRestored(RowName.ToString() + TEXT(".") + StrProperty->GetName(), CleanSourceText);
							// 还原
							DataTable->Modify();
							*StrValue = CleanSourceText;
							TranslatedFieldCount++;
							UE_LOG(LogTemp, Log, TEXT("Restored DataTable string field: %s.%s"), *RowName.ToString(), *StrProperty->GetName());
							continue;
						}

						if (bRestoreOnly)
						{
							continue;
						}

						TranslatedFieldCount++;
						FScopedTranslationTally::SetNextLocation(RowName.ToString() + TEXT(".") + StrProperty->GetName());
						// 翻译文本
						FCommentTranslator::TranslateText(
							CleanSourceText,
							FOnTranslationComplete::CreateLambda([WeakTable = TWeakObjectPtr<UDataTable>(DataTable), RowStruct, RowName, StrProperty, CleanSourceText](const FString& TranslatedText)
							{
								UDataTable* Table = WeakTable.Get();
								uint8* Row = (Table && Table->GetRowStruct() == RowStruct) ? Table->FindRowUnchecked(RowName) : nullptr;
								if (!Row)
								{
									FScopedTranslationTally::MarkReplyNotWritten(Table
										? TEXT("这一行已经不存在，译文没有写入 | The row no longer exists; the translation was not written")
										: TEXT("资产已经不在了，译文没有写入 | The asset is gone; the translation was not written"));
									return;
								}
								const FString NewText = GetDefault<ULanguageOneSettings>()->FormatBilingual(CleanSourceText, TranslatedText);

								// 修改 DataTable
								Table->Modify();
								FString* StrValue = StrProperty->ContainerPtrToValuePtr<FString>(Row);
								*StrValue = NewText;
								
								UE_LOG(LogTemp, Log, TEXT("Translated DataTable string field: %s.%s"), *RowName.ToString(), *StrProperty->GetName());
							}),
							FOnTranslationError::CreateLambda([RowName](const FString& ErrorMessage)
							{
								UE_LOG(LogTemp, Error, TEXT("Failed to translate DataTable row %s: %s"), *RowName.ToString(), *ErrorMessage);
							})
						);
					}
				}
			}
		}
	}

	if (TranslatedFieldCount > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("DataTable: %s (%d fields restored or sent for translation)"), *DataTable->GetName(), TranslatedFieldCount);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("No translatable text fields found in DataTable: %s"), *DataTable->GetName());
	}
}

namespace
{
	const TCHAR* const AssetGoneReason = TEXT("资产已经不在了，译文没有写入 | The asset is gone; the translation was not written");

	FBPVariableDescription* FindBlueprintVariable(UBlueprint* Blueprint, FName VarName)
	{
		return Blueprint ? Blueprint->NewVariables.FindByPredicate([VarName](const FBPVariableDescription& Variable) { return Variable.VarName == VarName; }) : nullptr;
	}

	/** Marks the blueprint changed, so saving picks it up. */
	void MarkTranslatedBlueprintModified(UBlueprint* Blueprint)
	{
		Blueprint->Modify();
		FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
	}
}

void FAssetTranslator::TranslateWidgetBlueprint(UObject* Asset, bool bSilent)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
	if (!Blueprint)
	{
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Translating Widget Blueprint: %s"), *Blueprint->GetName());

	// 获取 Widget Tree
	UUserWidget* DefaultWidget = Cast<UUserWidget>(Blueprint->GeneratedClass->GetDefaultObject());
	if (!DefaultWidget || !DefaultWidget->WidgetTree)
	{
		UE_LOG(LogTemp, Warning, TEXT("Widget Blueprint has no widget tree: %s"), *Blueprint->GetName());
		return;
	}

	TArray<UWidget*> AllWidgets;
	DefaultWidget->WidgetTree->GetAllWidgets(AllWidgets);

	const TWeakObjectPtr<UBlueprint> WeakBlueprint(Blueprint);
	bool bRestoredAny = false;

	// Restores one widget text, or translates it and writes the result back if the widget and blueprint still exist.
	auto HandleText = [&](UWidget* Widget, const FText& Current, TFunction<void(UWidget*, const FText&)> SetText)
	{
		const FString Text = Current.ToString();
		if (Text.IsEmpty())
		{
			return;
		}
		if (bSilent && HasTranslation(Text))
		{
			const FString CleanText = StripExistingTranslation(Text);
			FScopedTranslationTally::NoteRestored(Widget->GetName(), CleanText);
			SetText(Widget, FText::FromString(CleanText));
			bRestoredAny = true;
			return;
		}
		TranslateSingleText(
			Widget->GetName(),
			Text,
			[WeakWidget = TWeakObjectPtr<UWidget>(Widget), WeakBlueprint, SetText](const FString& TranslatedText)
			{
				UWidget* Target = WeakWidget.Get();
				UBlueprint* Owner = WeakBlueprint.Get();
				if (!Target || !Owner)
				{
					FScopedTranslationTally::MarkReplyNotWritten(AssetGoneReason);
					return;
				}
				SetText(Target, FText::FromString(TranslatedText));
				MarkTranslatedBlueprintModified(Owner);
				UE_LOG(LogTemp, Log, TEXT("Translated widget text: %s"), *Target->GetName());
			},
			[]() {}
		);
	};

	for (UWidget* Widget : AllWidgets)
	{
		if (UTextBlock* TextBlock = Cast<UTextBlock>(Widget))
		{
			HandleText(TextBlock, TextBlock->GetText(), [](UWidget* Target, const FText& Text) { CastChecked<UTextBlock>(Target)->SetText(Text); });
		}
		else if (UEditableText* EditableText = Cast<UEditableText>(Widget))
		{
			HandleText(EditableText, LanguageOneUMGHelper::GetEditableTextHintText(EditableText), [](UWidget* Target, const FText& Text) { CastChecked<UEditableText>(Target)->SetHintText(Text); });
		}
		else if (UEditableTextBox* EditableTextBox = Cast<UEditableTextBox>(Widget))
		{
			HandleText(EditableTextBox, LanguageOneUMGHelper::GetEditableTextBoxHintText(EditableTextBox), [](UWidget* Target, const FText& Text) { CastChecked<UEditableTextBox>(Target)->SetHintText(Text); });
		}
		else if (URichTextBlock* RichTextBlock = Cast<URichTextBlock>(Widget))
		{
			HandleText(RichTextBlock, RichTextBlock->GetText(), [](UWidget* Target, const FText& Text) { CastChecked<URichTextBlock>(Target)->SetText(Text); });
		}
	}

	if (bRestoredAny)
	{
		MarkTranslatedBlueprintModified(Blueprint);
	}
}

void FAssetTranslator::TranslateBlueprint(UObject* Asset, bool bSilent)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
	if (!Blueprint)
	{
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Translating Blueprint: %s"), *Blueprint->GetName());

	const TWeakObjectPtr<UBlueprint> WeakBlueprint(Blueprint);
	bool bRestoredAny = false;

	// 翻译变量描述
	// 注意：某些蓝图类型（如 ControlRig）可能有特殊的变量结构，需要安全检查
	for (FBPVariableDescription& Variable : Blueprint->NewVariables)
	{
		if (Variable.VarName.IsNone())
		{
			continue;
		}
		const FName VarName = Variable.VarName;

		// 翻译 Tooltip（使用兼容性辅助函数）
		const FString TooltipValue = LanguageOneBlueprintHelper::GetVariableTooltip(Variable);
		if (!TooltipValue.IsEmpty())
		{
			if (bSilent && HasTranslation(TooltipValue))
			{
				const FString CleanText = StripExistingTranslation(TooltipValue);
				FScopedTranslationTally::NoteRestored(VarName.ToString(), CleanText);
				LanguageOneBlueprintHelper::SetVariableTooltip(Variable, CleanText);
				bRestoredAny = true;
			}
			else
			{
				TranslateSingleText(
					VarName.ToString(),
					TooltipValue,
					[WeakBlueprint, VarName](const FString& TranslatedText)
					{
						FBPVariableDescription* Target = FindBlueprintVariable(WeakBlueprint.Get(), VarName);
						if (!Target)
						{
							FScopedTranslationTally::MarkReplyNotWritten(AssetGoneReason);
							return;
						}
						LanguageOneBlueprintHelper::SetVariableTooltip(*Target, TranslatedText);
						MarkTranslatedBlueprintModified(WeakBlueprint.Get());
						UE_LOG(LogTemp, Log, TEXT("Translated variable tooltip: %s"), *VarName.ToString());
					},
					[]() {}
				);
			}
		}

		// 翻译 Category
		const FString CategoryValue = Variable.Category.ToString();
		if (!CategoryValue.IsEmpty())
		{
			const FString Where = VarName.ToString() + TEXT(" · Category");
			if (bSilent && HasTranslation(CategoryValue))
			{
				const FString CleanText = StripExistingTranslation(CategoryValue);
				FScopedTranslationTally::NoteRestored(Where, CleanText);
				Variable.Category = FText::FromString(CleanText);
				bRestoredAny = true;
			}
			else
			{
				TranslateSingleText(
					Where,
					CategoryValue,
					[WeakBlueprint, VarName](const FString& TranslatedText)
					{
						FBPVariableDescription* Target = FindBlueprintVariable(WeakBlueprint.Get(), VarName);
						if (!Target)
						{
							FScopedTranslationTally::MarkReplyNotWritten(AssetGoneReason);
							return;
						}
						Target->Category = FText::FromString(TranslatedText);
						MarkTranslatedBlueprintModified(WeakBlueprint.Get());
					},
					[]() {}
				);
			}
		}
	}

	// 翻译函数图表
	TArray<UEdGraph*> AllGraphs;
	Blueprint->GetAllGraphs(AllGraphs);

	for (UEdGraph* Graph : AllGraphs)
	{
		if (!Graph)
		{
			continue;
		}

		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (!Node)
			{
				continue;
			}

			// 节点注释
			if (!Node->NodeComment.IsEmpty())
			{
				const FString Where = Graph->GetName() + TEXT(" · ") + Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
				if (bSilent && HasTranslation(Node->NodeComment))
				{
					const FString CleanText = StripExistingTranslation(Node->NodeComment);
					FScopedTranslationTally::NoteRestored(Where, CleanText);
					Node->Modify();
					Node->NodeComment = CleanText;
					bRestoredAny = true;
				}
				else
				{
					TranslateSingleText(
						Where,
						Node->NodeComment,
						[WeakNode = TWeakObjectPtr<UEdGraphNode>(Node), WeakBlueprint](const FString& TranslatedText)
						{
							UEdGraphNode* Target = WeakNode.Get();
							if (!Target || !WeakBlueprint.IsValid())
							{
								FScopedTranslationTally::MarkReplyNotWritten(AssetGoneReason);
								return;
							}
							Target->Modify();
							Target->NodeComment = TranslatedText;
							MarkTranslatedBlueprintModified(WeakBlueprint.Get());
						},
						[]() {}
					);
				}
			}

			// 函数入口节点的描述（存在 MetaData 里）
			if (UK2Node_FunctionEntry* FunctionEntry = Cast<UK2Node_FunctionEntry>(Node))
			{
				// Only a tooltip stored on the function can be written back; the engine's default text cannot.
				const bool bHasOwnTooltip = LanguageOneBlueprintMetadataHelper::HasMetaData(FunctionEntry->MetaData, FBlueprintMetadata::MD_Tooltip);
				const FString TooltipStr = FunctionEntry->GetTooltipText().ToString();
				if (bHasOwnTooltip && !TooltipStr.IsEmpty())
				{
					const FString Where = Graph->GetName() + TEXT(" · Tooltip");
					if (bSilent && HasTranslation(TooltipStr))
					{
						const FString CleanText = StripExistingTranslation(TooltipStr);
						FScopedTranslationTally::NoteRestored(Where, CleanText);
						FunctionEntry->Modify();
						if (LanguageOneBlueprintMetadataHelper::HasMetaData(FunctionEntry->MetaData, FBlueprintMetadata::MD_Tooltip))
						{
							LanguageOneBlueprintMetadataHelper::SetMetaData(FunctionEntry->MetaData, FBlueprintMetadata::MD_Tooltip, CleanText);
						}
						bRestoredAny = true;
					}
					else
					{
						TranslateSingleText(
							Where,
							TooltipStr,
							[WeakEntry = TWeakObjectPtr<UK2Node_FunctionEntry>(FunctionEntry), WeakBlueprint](const FString& TranslatedText)
							{
								UK2Node_FunctionEntry* Target = WeakEntry.Get();
								if (!Target || !WeakBlueprint.IsValid())
								{
									FScopedTranslationTally::MarkReplyNotWritten(AssetGoneReason);
									return;
								}
								Target->Modify();
								if (LanguageOneBlueprintMetadataHelper::HasMetaData(Target->MetaData, FBlueprintMetadata::MD_Tooltip))
								{
									LanguageOneBlueprintMetadataHelper::SetMetaData(Target->MetaData, FBlueprintMetadata::MD_Tooltip, TranslatedText);
								}
								MarkTranslatedBlueprintModified(WeakBlueprint.Get());
							},
							[]() {}
						);
					}
				}
			}
		}
	}

	if (bRestoredAny)
	{
		MarkTranslatedBlueprintModified(Blueprint);
	}
}

void FAssetTranslator::TranslateAssetMetadata(UObject* Asset, bool bSilent)
{
	if (!Asset)
	{
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Translating asset metadata: %s"), *Asset->GetName());

	// 获取资产的元数据
	UPackage* Package = Asset->GetOutermost();
	if (!Package)
	{
		return;
	}

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	FAssetData AssetData = LanguageOneAssetDataHelper::GetAssetByObjectPath(AssetRegistry, FSoftObjectPath(Asset));
	
	// 翻译资产描述
	FString Description;
	if (AssetData.GetTagValue("Description", Description) && !Description.IsEmpty())
	{
		if (bSilent && HasTranslation(Description))
		{
			FString CleanText = StripExistingTranslation(Description);
			Asset->Modify();
			// 设置元数据 (需要通过资产的元数据系统)
			// 注意：这里可能需要特殊的 API 来设置元数据，具体取决于资产类型
			UE_LOG(LogTemp, Log, TEXT("Restored asset description: %s"), *Asset->GetName());
			return;
		}

		TranslateSingleText(
			TEXT("Description"),
			Description,
			[Asset](const FString& TranslatedText)
			{
				Asset->Modify();
				// 设置元数据 (需要通过资产的元数据系统)
				UE_LOG(LogTemp, Log, TEXT("Translated asset description: %s"), *Asset->GetName());
			},
			[]() {}
		);
	}
}

void FAssetTranslator::TranslateSingleText(const FString& Where, const FString& SourceText, TFunction<void(const FString&)> OnSuccess, TFunction<void()> OnError)
{
	if (SourceText.IsEmpty() || bRestoreOnly)
	{
		return;
	}

	// 提取原文（避免重复翻译）
	FString CleanSourceText = StripExistingTranslation(SourceText);

	FScopedTranslationTally::SetNextLocation(Where);
	FCommentTranslator::TranslateText(
		CleanSourceText,
		FOnTranslationComplete::CreateLambda([CleanSourceText, OnSuccess](const FString& TranslatedText)
		{
			OnSuccess(GetDefault<ULanguageOneSettings>()->FormatBilingual(CleanSourceText, TranslatedText));
		}),
		FOnTranslationError::CreateLambda([OnError](const FString& ErrorMessage)
		{
			OnError();
			UE_LOG(LogTemp, Error, TEXT("Translation failed: %s"), *ErrorMessage);
		})
	);
}

void FAssetTranslator::ShowTranslationProgress(int32 Current, int32 Total, const FString& AssetName)
{
	// 已移除通知弹窗，只在日志输出
	if (Current >= Total)
	{
		UE_LOG(LogTemp, Log, TEXT("Translation completed: %s (%d/%d)"), *AssetName, Current, Total);
	}
}

void FAssetTranslator::ShowTranslationComplete(int32 SuccessCount, int32 TotalCount)
{
	// 已移除通知弹窗，只在日志输出
	UE_LOG(LogTemp, Log, TEXT("All translations completed: %d/%d successful"), SuccessCount, TotalCount);
}

// 实现 GetDisplayText 函数（移除隐藏标记，只返回译文部分）
FString LanguageOneStringTableHelper::GetDisplayText(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return Text;
	}
	
	// 检查是否有零宽字符隐藏标记（新格式）
	// 格式：标记原文标记\n---\n译文 或 译文\n---\n标记原文标记
	const TCHAR HiddenStartMarker[] = { 0x200B, 0x200C, 0 };
	const TCHAR HiddenEndMarker[] = { 0x200B, 0x200D, 0 };
	const FString HiddenStart(HiddenStartMarker);
	const FString HiddenEnd(HiddenEndMarker);
	
	int32 StartPos = Text.Find(HiddenStart, ESearchCase::CaseSensitive);
	if (StartPos != INDEX_NONE && StartPos >= 0)
	{
		int32 SearchStartPos = StartPos + HiddenStart.Len();
		int32 EndPos = Text.Find(HiddenEnd, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchStartPos);
		
		if (EndPos != INDEX_NONE && EndPos > StartPos)
		{
			// 找到标记，判断译文位置
			// 检查是否有 --- 分隔符
			const FString Separator = TEXT("\n---\n");
			int32 SeparatorPos = Text.Find(Separator, ESearchCase::CaseSensitive);
			
			if (SeparatorPos != INDEX_NONE)
			{
				// 有分隔符，判断标记在哪边
				if (StartPos < SeparatorPos && EndPos < SeparatorPos)
				{
					// 标记在分隔符左边：标记原文标记\n---\n译文
					// 译文在分隔符右边
					FString AfterSeparator = Text.Mid(SeparatorPos + Separator.Len());
					return AfterSeparator.TrimStartAndEnd();
				}
				else if (StartPos > SeparatorPos)
				{
					// 标记在分隔符右边：译文\n---\n标记原文标记
					// 译文在分隔符左边
					FString BeforeSeparator = Text.Left(SeparatorPos);
					return BeforeSeparator.TrimStartAndEnd();
				}
			}
			
			// 没有分隔符，使用旧逻辑
			if (StartPos == 0)
			{
				// 标记在开头：标记原文标记\n译文
				int32 AfterMarker = EndPos + HiddenEnd.Len();
				if (AfterMarker < Text.Len())
				{
					FString AfterMarkerText = Text.Mid(AfterMarker);
					return AfterMarkerText.TrimStartAndEnd();
				}
			}
			else
			{
				// 标记不在开头：译文\n标记原文标记
				FString BeforeMarker = Text.Left(StartPos);
				return BeforeMarker.TrimStartAndEnd();
			}
		}
	}
	
	// 检查是否有可见分隔符（旧格式或没有标记）
	const FString Separator = TEXT("\n---\n");
	if (Text.Contains(Separator))
	{
		FString Left, Right;
		if (Text.Split(Separator, &Left, &Right))
		{
			// 假设右边是译文
			return Right.TrimStartAndEnd();
		}
	}
	
	// 没有标记，返回原文本
	return Text;
}

void FAssetTranslator::RestoreSelectedAssets(const TArray<FAssetData>& SelectedAssets)
{
	if (SelectedAssets.Num() == 0)
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("请先选择要还原的资产 | Please select assets to restore"));
		return;
	}

	// 统计可还原资产
	TArray<FAssetData> RestorableAssets;
	for (const FAssetData& AssetData : SelectedAssets)
	{
		if (CanTranslateAsset(AssetData))
		{
			RestorableAssets.Add(AssetData);
		}
	}

	if (RestorableAssets.Num() == 0)
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("所选资产不支持还原 | Selected assets cannot be restored"));
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Starting restore for %d assets"), RestorableAssets.Num());
	PerformRestore(RestorableAssets);
}

bool FAssetTranslator::RestoreAsset(const FAssetData& AssetData)
{
	// The silent mode of each Translate* function restores what is already translated;
	// bRestoreOnly keeps it from translating the entries that have no translation yet.
	TGuardValue<bool> RestoreOnly(bRestoreOnly, true);
	return TranslateAsset(AssetData, true);
}

void FAssetTranslator::PerformRestore(const TArray<FAssetData>& TranslatableAssets)
{
	int32 SuccessCount = 0;
	for (const FAssetData& AssetData : TranslatableAssets)
	{
		SuccessCount += RestoreAsset(AssetData) ? 1 : 0;
	}
	UE_LOG(LogTemp, Log, TEXT("Asset restore completed: %d/%d success"), SuccessCount, TranslatableAssets.Num());
}

// 辅助函数：从文本中提取译文（移除原文部分）
static FString ExtractTranslationOnly(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return Text;
	}
	
	// 检查是否有零宽字符隐藏标记（新格式）
	// 格式：标记原文标记\n---\n译文 或 译文\n---\n标记原文标记
	const TCHAR HiddenStartMarker[] = { 0x200B, 0x200C, 0 }; // ZWSP + ZWNJ
	const TCHAR HiddenEndMarker[] = { 0x200B, 0x200D, 0 };   // ZWSP + ZWJ
	const FString HiddenStart(HiddenStartMarker);
	const FString HiddenEnd(HiddenEndMarker);
	
	int32 StartPos = Text.Find(HiddenStart, ESearchCase::CaseSensitive);
	if (StartPos != INDEX_NONE && StartPos >= 0)
	{
		int32 SearchStartPos = StartPos + HiddenStart.Len();
		int32 EndPos = Text.Find(HiddenEnd, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchStartPos);
		
		if (EndPos != INDEX_NONE && EndPos > StartPos)
		{
			// 找到标记，判断译文位置
			// 新格式：标记原文标记\n---\n译文 或 译文\n---\n标记原文标记
			const FString Separator = TEXT("\n---\n");
			int32 SeparatorPos = Text.Find(Separator, ESearchCase::CaseSensitive);
			
			if (SeparatorPos != INDEX_NONE)
			{
				// 有分隔符，判断标记在哪边
				if (StartPos < SeparatorPos && EndPos < SeparatorPos)
				{
					// 标记在分隔符左边：标记原文标记\n---\n译文
					// 译文在分隔符右边
					FString AfterSeparator = Text.Mid(SeparatorPos + Separator.Len());
					return AfterSeparator.TrimStartAndEnd();
				}
				else if (StartPos > SeparatorPos)
				{
					// 标记在分隔符右边：译文\n---\n标记原文标记
					// 译文在分隔符左边
					FString BeforeSeparator = Text.Left(SeparatorPos);
					return BeforeSeparator.TrimStartAndEnd();
				}
			}
			
			// 没有分隔符，使用旧逻辑
			if (StartPos == 0)
			{
				// 标记在开头：标记原文标记\n译文
				int32 AfterMarker = EndPos + HiddenEnd.Len();
				if (AfterMarker < Text.Len())
				{
					FString AfterMarkerText = Text.Mid(AfterMarker);
					return AfterMarkerText.TrimStartAndEnd();
				}
			}
			else
			{
				// 标记不在开头：译文\n标记原文标记
				FString BeforeMarker = Text.Left(StartPos);
				return BeforeMarker.TrimStartAndEnd();
			}
		}
	}
	
	// 检查是否有可见分隔符（旧格式或没有标记）
	const FString Separator = TEXT("\n---\n");
	if (Text.Contains(Separator))
	{
		FString Left, Right;
		if (Text.Split(Separator, &Left, &Right))
		{
			// 没有标记，根据设置判断
			const ULanguageOneSettings* Settings = GetDefault<ULanguageOneSettings>();
			if (Settings->bTranslationAboveOriginal)
			{
				// 译文在上方：译文\n---\n原文
				// 译文在左边
				return Left.TrimStartAndEnd();
			}
			else
			{
				// 译文在下方（默认）：原文\n---\n译文
				// 译文在右边
				return Right.TrimStartAndEnd();
			}
		}
	}
	
	// 没有标记，返回原文本
	return Text;
}

// 辅助函数：检查文本是否处于双语模式（有原文标记）
static bool IsBilingualMode(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return false;
	}
	
	// 检查是否有零宽字符隐藏标记和 --- 分隔符（新格式）
	const TCHAR HiddenStartMarker[] = { 0x200B, 0x200C, 0 }; // ZWSP + ZWNJ
	const TCHAR HiddenEndMarker[] = { 0x200B, 0x200D, 0 };   // ZWSP + ZWJ
	const FString HiddenStart(HiddenStartMarker);
	const FString HiddenEnd(HiddenEndMarker);
	
	// 新格式：有隐藏标记和 --- 分隔符
	if (Text.Contains(HiddenStart) && Text.Contains(HiddenEnd) && Text.Contains(TEXT("\n---\n")))
	{
		return true;
	}
	
	// 兼容旧格式：只有 --- 分隔符
	if (Text.Contains(TEXT("\n---\n")))
	{
		return true;
	}
	
	return false;
}

void FAssetTranslator::ClearOriginalText(const TArray<FAssetData>& SelectedAssets)
{
	if (SelectedAssets.Num() == 0)
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("请先选择要清除原文的资产 | Please select assets to clear original text"));
		return;
	}

	// 统计可清除原文的资产
	TArray<FAssetData> ClearableAssets;
	for (const FAssetData& AssetData : SelectedAssets)
	{
		if (CanTranslateAsset(AssetData))
		{
			ClearableAssets.Add(AssetData);
		}
	}

	if (ClearableAssets.Num() == 0)
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("所选资产不支持清除原文 | Selected assets cannot clear original text"));
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Starting clear original text for %d assets"), ClearableAssets.Num());
	
	if (FAssetTranslatorUI::ConfirmClearOriginal(ClearableAssets.Num()))
	{
		PerformClearOriginal(ClearableAssets);
	}
}

bool FAssetTranslator::ClearOriginalAsset(const FAssetData& AssetData, bool& bOutTypeHandled)
{
	bOutTypeHandled = false;
	UObject* Asset = AssetData.GetAsset();
	if (!Asset || !CanTranslateAsset(AssetData))
	{
		return false;
	}

	const FString ClassName = LanguageOneAssetDataHelper::GetAssetClassName(AssetData);

	if (ClassName.Contains(TEXT("StringTable")))
	{
		bOutTypeHandled = true;
		UStringTable* StringTable = Cast<UStringTable>(Asset);
		if (StringTable)
		{
			FStringTableConstRef StringTableData = StringTable->GetStringTable();
			TArray<FString> Keys;
			LanguageOneStringTableHelper::EnumerateStringTableKeys(StringTableData, Keys);
			
			StringTable->Modify();
			for (const FString& Key : Keys)
			{
				FString CurrentText = LanguageOneStringTableHelper::FindStringTableEntry(StringTableData, Key);
				if (HasTranslation(CurrentText))
				{
					FString TranslationOnly = ExtractTranslationOnly(CurrentText);
					LanguageOneStringTableHelper::SetStringTableEntry(StringTable, Key, TranslationOnly);
					// 清除元数据中的原文
					LanguageOneStringTableHelper::RemoveStringTableEntryMetaData(StringTable, Key, GetOriginalTextMetaDataId());
				}
			}
			RefreshStringTableEditor(StringTable);
		}
	}
	else if (ClassName.Contains(TEXT("DataTable")))
	{
		bOutTypeHandled = true;
		UDataTable* DataTable = Cast<UDataTable>(Asset);
		if (DataTable)
		{
			DataTable->Modify();
			TArray<FName> RowNames = DataTable->GetRowNames();
			const UScriptStruct* RowStruct = DataTable->GetRowStruct();
			if (RowStruct)
			{
				for (const FName& RowName : RowNames)
				{
					uint8* RowData = DataTable->FindRowUnchecked(RowName);
					if (RowData)
					{
						for (TFieldIterator<FProperty> It(const_cast<UScriptStruct*>(RowStruct)); It; ++It)
						{
							FProperty* Property = *It;
							if (FTextProperty* TextProperty = CastField<FTextProperty>(Property))
							{
								FText* TextValue = TextProperty->ContainerPtrToValuePtr<FText>(RowData);
								if (TextValue && HasTranslation(TextValue->ToString()))
								{
									FString TranslationOnly = ExtractTranslationOnly(TextValue->ToString());
									*TextValue = FText::FromString(TranslationOnly);
								}
							}
							else if (FStrProperty* StrProperty = CastField<FStrProperty>(Property))
							{
								FString* StrValue = StrProperty->ContainerPtrToValuePtr<FString>(RowData);
								if (StrValue && HasTranslation(*StrValue))
								{
									FString TranslationOnly = ExtractTranslationOnly(*StrValue);
									*StrValue = TranslationOnly;
								}
							}
						}
					}
				}
			}
		}
	}
	return true;
}

void FAssetTranslator::PerformClearOriginal(const TArray<FAssetData>& TranslatableAssets)
{
	int32 SuccessCount = 0;
	for (const FAssetData& AssetData : TranslatableAssets)
	{
		bool bTypeHandled = false;
		SuccessCount += ClearOriginalAsset(AssetData, bTypeHandled) && bTypeHandled ? 1 : 0;
	}
	UE_LOG(LogTemp, Log, TEXT("Clear original text completed: %d/%d success"), SuccessCount, TranslatableAssets.Num());
}

void FAssetTranslator::ToggleDisplayMode(const TArray<FAssetData>& SelectedAssets)
{
	if (SelectedAssets.Num() == 0)
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("请先选择要切换显示模式的资产 | Please select assets to toggle display mode"));
		return;
	}

	// 统计可切换的资产
	TArray<FAssetData> ToggleableAssets;
	for (const FAssetData& AssetData : SelectedAssets)
	{
		if (CanTranslateAsset(AssetData))
		{
			ToggleableAssets.Add(AssetData);
		}
	}

	if (ToggleableAssets.Num() == 0)
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("所选资产不支持切换显示模式 | Selected assets cannot toggle display mode"));
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("Starting toggle display mode for %d assets"), ToggleableAssets.Num());
	PerformToggleDisplayMode(ToggleableAssets);
}

void FAssetTranslator::PerformToggleDisplayMode(const TArray<FAssetData>& TranslatableAssets)
{
	// 切换每个资产的显示模式
	for (int32 i = 0; i < TranslatableAssets.Num(); i++)
	{
		const FAssetData& AssetData = TranslatableAssets[i];
		
		UObject* Asset = AssetData.GetAsset();
		if (!Asset)
		{
			continue;
		}

		FString ClassName = LanguageOneAssetDataHelper::GetAssetClassName(AssetData);
		
		if (ClassName.Contains(TEXT("StringTable")))
		{
			UStringTable* StringTable = Cast<UStringTable>(Asset);
			if (StringTable)
			{
				FStringTableConstRef StringTableData = StringTable->GetStringTable();
				TArray<FString> Keys;
				LanguageOneStringTableHelper::EnumerateStringTableKeys(StringTableData, Keys);

				StringTable->Modify();
				for (const FString& Key : Keys)
				{
					FString CurrentText = LanguageOneStringTableHelper::FindStringTableEntry(StringTableData, Key);
					if (HasTranslation(CurrentText))
					{
						const FString MetaOriginalText = LanguageOneStringTableHelper::GetStringTableEntryMetaData(StringTableData, Key, GetOriginalTextMetaDataId());
						FString NewText;
						if (IsBilingualMode(CurrentText))
						{
							// 切换到原文模式：只显示原文
							NewText = StripExistingTranslation(CurrentText, MetaOriginalText);
						}
						else
						{
							// 切换到双语模式：显示原文\n译文 或 译文\n原文
							FString OriginalText = MetaOriginalText;
							
							// 元数据中没有原文时，尝试从当前文本提取
							if (OriginalText.IsEmpty())
							{
								OriginalText = StripExistingTranslation(CurrentText);
							}
							
							// 当前文本就是译文（因为是从原文模式切换过来的）
							NewText = GetDefault<ULanguageOneSettings>()->FormatBilingual(OriginalText, CurrentText);
							
							// 恢复元数据
							LanguageOneStringTableHelper::SetStringTableEntryMetaData(StringTable, Key, GetOriginalTextMetaDataId(), OriginalText);
						}
						LanguageOneStringTableHelper::SetStringTableEntry(StringTable, Key, NewText);
					}
				}
				RefreshStringTableEditor(StringTable);  // 保持实时刷新功能不变！
			}
		}
		// 其他资产类型的切换逻辑类似...
		
	}
	
	UE_LOG(LogTemp, Log, TEXT("Toggle display mode completed: %d assets"), TranslatableAssets.Num());
}
