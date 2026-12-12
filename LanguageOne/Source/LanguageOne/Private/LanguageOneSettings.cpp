/*
 * @Description: 
 * @Author: Bullet.S
 * @Date: 2025-12-12 16:28:22
 * @LastEditors: Bullet.S
 * @LastEditTime: 2025-12-17 11:59:15
 * @Email: animator.bullet@foxmail.com
 */
// Copyright Epic Games, Inc. All Rights Reserved.

#include "LanguageOneSettings.h"
#include "LanguageOneCompatibility.h"
#include "LanguageOneText.h"
#include "UObject/UnrealType.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

ULanguageOneSettings::ULanguageOneSettings()
	: SourceEditorLanguage(EEditorLanguage::English) // 默认语言A：英文
	, TargetEditorLanguage(EEditorLanguage::ChineseSimplified) // 默认语言B：中文
	, CurrentEditorLanguage(TEXT(""))
	, TranslateProvider(ETranslateProvider::MicrosoftFree)  // 默认使用微软Bing翻译（免费，国内外均可直连）
	, bEnableAutoFallback(true)
	, BaiduAppId(TEXT(""))
	, BaiduSecretKey(TEXT(""))
	, GoogleApiKey(TEXT(""))
	, CustomApiUrl(TEXT(""))
	, CustomApiKey(TEXT(""))
	, TargetLanguage(ETranslateTargetLanguage::Chinese)
	, bTranslationAboveOriginal(false)  // 默认译文在下方（原文在上方）
	, bConfirmBeforeAssetTranslation(false)  // 默认不需要确认
	, bVerboseAssetTranslationLog(false)  // 默认不显示详细日志
{
}

FString ULanguageOneSettings::FormatBilingual(const FString& OriginalText, const FString& TranslatedText) const
{
	if (bTranslationAboveOriginal)
	{
		return TranslatedText + TEXT("\n---\n") + OriginalText;
	}
	return OriginalText + TEXT("\n---\n") + TranslatedText;
}

namespace
{
	// 去掉 ini 文本里的一个段（段头到下一个段头之前），其余内容和换行符原样保留。
	bool RemoveIniSection(const FString& Text, const FString& SectionName, FString& OutText)
	{
		const FString Header = TEXT("[") + SectionName + TEXT("]");
		bool bInSection = false;
		bool bRemoved = false;
		int32 LineStart = 0;
		while (LineStart < Text.Len())
		{
			int32 LineEnd = Text.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, LineStart);
			LineEnd = LineEnd == INDEX_NONE ? Text.Len() : LineEnd + 1;
			const FString Line = Text.Mid(LineStart, LineEnd - LineStart);
			const FString Trimmed = Line.TrimStartAndEnd();
			if (Trimmed.StartsWith(TEXT("[")))
			{
				bInSection = Trimmed.Equals(Header, ESearchCase::IgnoreCase);
				bRemoved |= bInSection;
			}
			if (!bInSection)
			{
				OutText += Line;
			}
			LineStart = LineEnd;
		}
		return bRemoved;
	}
}

bool ULanguageOneSettings::MoveSettingsOutOfProjectConfig(FString& OutProjectIniPath, FString& OutError)
{
	OutProjectIniPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultEditorPerProjectUserSettings.ini"));
	TArray<uint8> Bytes;
	if (!FPaths::FileExists(OutProjectIniPath) || !FFileHelper::LoadFileToArray(Bytes, *OutProjectIniPath))
	{
		return false;
	}

	FString Text;
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	const FString SectionName = StaticClass()->GetPathName();
	FString Remaining;
	if (!RemoveIniSection(Text, SectionName, Remaining))
	{
		return false;
	}

	if (IFileManager::Get().IsReadOnly(*OutProjectIniPath))
	{
		OutError = TEXT("read-only");
		return false;
	}

	// 先改文件：改不了就什么都不动，设置照旧从项目文件里读。
	bool bWritten = false;
	if (Remaining.TrimStartAndEnd().IsEmpty())
	{
		bWritten = IFileManager::Get().Delete(*OutProjectIniPath);
	}
	else
	{
		const bool bUtf16 = Bytes.Num() >= 2 && ((Bytes[0] == 0xFF && Bytes[1] == 0xFE) || (Bytes[0] == 0xFE && Bytes[1] == 0xFF));
		const bool bUtf8Bom = Bytes.Num() >= 3 && Bytes[0] == 0xEF && Bytes[1] == 0xBB && Bytes[2] == 0xBF;
		const FFileHelper::EEncodingOptions Encoding = bUtf16 ? FFileHelper::EEncodingOptions::ForceUnicode
			: bUtf8Bom ? FFileHelper::EEncodingOptions::ForceUTF8
			: FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
		bWritten = FFileHelper::SaveStringToFile(Remaining, *OutProjectIniPath, Encoding);
	}
	if (!bWritten)
	{
		OutError = TEXT("write failed");
		return false;
	}

	// 内存里的设置值不变；让底层不再含这一段，保存时就会把全部值写进用户自己的 Saved 配置。
	const FString IniFilename = StaticClass()->GetConfigName();
	LanguageOneConfigHelper::RemoveSectionFromLoadedLayers(SectionName, IniFilename);
	ULanguageOneSettings* Settings = GetMutableDefault<ULanguageOneSettings>();
	Settings->SaveConfig();
	LanguageOneConfigHelper::MarkDirty(IniFilename);
	GConfig->Flush(false, IniFilename);
	return true;
}

namespace
{
	// 第一次看到的双语原文，之后每次切换语言都从它重新挑。
	TMap<FString, FString>& BilingualOriginals()
	{
		static TMap<FString, FString> Originals;
		return Originals;
	}

	void PickMetaData(const FString& Id, const FString& Current, TFunctionRef<void(const FString&)> Set)
	{
		const FString* Original = BilingualOriginals().Find(Id);
		if (!Original)
		{
			if (!Current.Contains(TEXT(" | ")))
			{
				return;
			}
			Original = &BilingualOriginals().Add(Id, Current);
		}
		Set(LanguageOneText::Pick(*Original));
	}
}

void ULanguageOneSettings::ApplyEditorLanguage()
{
#if WITH_METADATA
	static const FName Keys[] = { FName(TEXT("DisplayName")), FName(TEXT("ToolTip")), FName(TEXT("Category")) };
	for (TFieldIterator<FProperty> It(StaticClass()); It; ++It)
	{
		FProperty* Property = *It;
		for (const FName& Key : Keys)
		{
			PickMetaData(Property->GetName() + TEXT(".") + Key.ToString(), Property->GetMetaData(Key),
				[Property, &Key](const FString& Value) { Property->SetMetaData(Key, *Value); });
		}
	}

	const UEnum* Enums[] = { StaticEnum<ETranslateTargetLanguage>(), StaticEnum<ETranslateProvider>(), StaticEnum<EEditorLanguage>() };
	for (const UEnum* Enum : Enums)
	{
		// The last entry is the generated _MAX.
		for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
		{
			PickMetaData(Enum->GetName() + TEXT(".") + FString::FromInt(Index), Enum->GetMetaData(TEXT("DisplayName"), Index),
				[Enum, Index](const FString& Value) { Enum->SetMetaData(TEXT("DisplayName"), *Value, Index); });
		}
	}
#endif
}
