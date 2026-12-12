// Copyright Epic Games, Inc. All Rights Reserved.

#include "SAssetTranslationPanel.h"

#include "AssetTranslator.h"
#include "AssetTranslatorUI.h"
#include "ContentBrowserModule.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "ISettingsModule.h"
#include "LanguageOneCompatibility.h"
#include "LanguageOneSettings.h"
#include "LanguageOneText.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

using LanguageOneText::PickText;
using LanguageOneText::LiveText;

namespace
{
	// Same palette as Asset Doctor One, so the two tools read alike.
	const FLinearColor ColorGood(0.37f, 0.85f, 0.48f);
	const FLinearColor ColorWarning(1.f, 0.6f, 0.3f);
	const FLinearColor ColorError(1.f, 0.37f, 0.37f);
	const FLinearColor ColorInfo(0.44f, 0.7f, 1.f);
	const FLinearColor ColorIdle(0.4f, 0.4f, 0.4f);

	const FName ColumnStatus(TEXT("Status"));
	const FName ColumnWhere(TEXT("Where"));
	const FName ColumnSource(TEXT("Source"));
	const FName ColumnResult(TEXT("Result"));

	FLinearColor StateColor(EAssetRowState State)
	{
		switch (State)
		{
		case EAssetRowState::Working: return ColorInfo;
		case EAssetRowState::Done: return ColorGood;
		case EAssetRowState::Partial: return ColorWarning;
		case EAssetRowState::Failed: return ColorError;
		default: return ColorIdle;
		}
	}

	FText EnumDisplayName(const UEnum* Enum, int64 Value)
	{
		return Enum ? PickText(Enum->GetDisplayNameTextByValue(Value).ToString()) : FText::GetEmpty();
	}

	bool IsFreeService(ETranslateProvider Provider)
	{
		return Provider == ETranslateProvider::GoogleFree || Provider == ETranslateProvider::MicrosoftFree
			|| Provider == ETranslateProvider::YoudaoFree || Provider == ETranslateProvider::TencentFree;
	}

	FText AssetTypeName(const FAssetData& Asset)
	{
		FString ClassName = LanguageOneAssetDataHelper::GetAssetClassName(Asset);
		int32 Dot = INDEX_NONE;
		if (ClassName.FindLastChar(TEXT('.'), Dot))
		{
			ClassName.RightChopInline(Dot + 1);
		}
		if (ClassName == TEXT("StringTable")) { return PickText(TEXT("字符串表 | String Table")); }
		if (ClassName == TEXT("DataTable")) { return PickText(TEXT("数据表 | Data Table")); }
		if (ClassName == TEXT("WidgetBlueprint")) { return PickText(TEXT("控件蓝图 | Widget Blueprint")); }
		if (ClassName == TEXT("Blueprint")) { return PickText(TEXT("蓝图 | Blueprint")); }
		return FText::FromString(ClassName);
	}

	/** Shows the half of a "中文 | English" message that matches the editor; other text unchanged. */
	FText PickString(const FString& Text)
	{
		return FText::FromString(LanguageOneText::Pick(Text));
	}

	/** The first line, with "…" when there is more; the full text goes in the tooltip. */
	FString OneLine(const FString& Text)
	{
		FString First, Rest;
		if (!Text.TrimStartAndEnd().Split(TEXT("\n"), &First, &Rest))
		{
			return Text.TrimStartAndEnd();
		}
		return First.TrimEnd() + TEXT(" …");
	}

	/** First line of a failure reason, in the editor's language, without the "…". */
	FText ReasonLine(const FString& Reason)
	{
		FString First, Rest;
		const FString Picked = LanguageOneText::Pick(Reason).TrimStartAndEnd();
		return FText::FromString(Picked.Split(TEXT("\n"), &First, &Rest) ? First.TrimEnd() : Picked);
	}

	/** What the row says after the last operation, next to the asset name. */
	FText RowResultText(const FAssetTranslationRow& Row)
	{
		if (!Row.bSupported)
		{
			return PickText(TEXT("不支持这类资产 | This asset type is not supported"));
		}
		if (Row.LastOp == EAssetTranslationOp::None)
		{
			return FText::GetEmpty();
		}
		if (Row.bLoadFailed)
		{
			return PickText(TEXT("无法加载资产 | Could not load the asset"));
		}

		const FTranslationTally Tally = Row.Tally.IsValid() ? *Row.Tally : FTranslationTally();
		if (Row.LastOp == EAssetTranslationOp::Clear)
		{
			return Row.NumCleared > 0
				? FText::Format(PickText(TEXT("已清除 {0} 条原文 | Original cleared from {0} {0}|plural(one=text,other=texts)")), Row.NumCleared)
				: PickText(TEXT("没有带译文的文本 | No translated text to clear"));
		}
		if (Row.LastOp == EAssetTranslationOp::Restore)
		{
			const int32 Restored = Tally.NumRestored();
			return Restored > 0
				? FText::Format(PickText(TEXT("已还原 {0} 条 | {0} restored")), Restored)
				: PickText(TEXT("没有可以还原的译文 | No translation to restore"));
		}

		if (Tally.IsWaiting())
		{
			return FText::Format(PickText(TEXT("正在翻译 {0} / {1} | Translating {0} / {1}")), Tally.Succeeded + Tally.Failed, Tally.Sent);
		}
		if (Tally.Sent == 0)
		{
			return PickText(TEXT("没有找到要翻译的文本 | No text to translate"));
		}
		if (Tally.Failed == 0)
		{
			return FText::Format(PickText(TEXT("{0} 条已翻译 | {0} translated")), Tally.Succeeded);
		}
		if (Tally.Succeeded == 0)
		{
			return FText::Format(PickText(TEXT("{0} 条失败 | {0} failed")), Tally.Failed);
		}
		return FText::Format(PickText(TEXT("{0} 条已翻译，{1} 条失败 | {0} translated, {1} failed")), Tally.Succeeded, Tally.Failed);
	}

	/** A coloured dot, or a spinner while the text is waiting for its translation. */
	TSharedRef<SWidget> MakeStatusDot(TFunction<bool()> IsWaiting, TFunction<FSlateColor()> GetColor)
	{
		return SNew(SBox).WidthOverride(14.f).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex_Lambda([IsWaiting] { return IsWaiting() ? 1 : 0; })
				+ SWidgetSwitcher::Slot()
				[
					SNew(STextBlock)
					.Text(INVTEXT("●"))
					.ColorAndOpacity_Lambda([GetColor] { return GetColor(); })
				]
				+ SWidgetSwitcher::Slot()
				[
					SNew(SCircularThrobber).Radius(5.f)
				]
			];
	}

	/** One text of the selected asset: status, where it is, the original, and the translation or why it failed. */
	class SEntryRow : public SMultiColumnTableRow<TSharedPtr<FAssetTranslationEntryView>>
	{
	public:
		SLATE_BEGIN_ARGS(SEntryRow) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& Owner, TSharedPtr<FAssetTranslationEntryView> InEntry)
		{
			Entry = InEntry;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments().Padding(FMargin(0.f, 2.f)), Owner);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
		{
			const TSharedPtr<FAssetTranslationEntryView> View = Entry;
			if (Column == ColumnStatus)
			{
				return SNew(SBox).HAlign(HAlign_Center)
					[
						MakeStatusDot(
							[View] { return View->Get().State == ETranslationEntryState::Waiting; },
							[View]
							{
								switch (View->Get().State)
								{
								case ETranslationEntryState::Translated: return FSlateColor(ColorGood);
								case ETranslationEntryState::Failed: return FSlateColor(ColorError);
								case ETranslationEntryState::Restored: return FSlateColor(ColorInfo);
								default: return FSlateColor(ColorIdle);
								}
							})
					];
			}
			if (Column == ColumnWhere)
			{
				const FString& Where = View->Get().Where;
				const FText WhereText = FText::FromString(Where.IsEmpty() ? FString(TEXT("—")) : Where);
				return MakeCell(WhereText, FSlateColor::UseSubduedForeground(), WhereText);
			}
			if (Column == ColumnSource)
			{
				return MakeCell(FText::FromString(OneLine(View->Get().Source)), FSlateColor::UseForeground(), FText::FromString(View->Get().Source));
			}
			// The translation, why it failed, or what Restore did. Live: the reply may still be on its way.
			return SNew(SBox).Padding(FMargin(4.f, 0.f)).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([View] { return FText::FromString(OneLine(ResultText(View->Get()).ToString())); })
					.ToolTipText_Lambda([View] { return ResultText(View->Get()); })
					.ColorAndOpacity_Lambda([View]
					{
						const ETranslationEntryState State = View->Get().State;
						return State == ETranslationEntryState::Failed ? FSlateColor(ColorError)
							: State == ETranslationEntryState::Translated ? FSlateColor::UseForeground()
							: FSlateColor::UseSubduedForeground();
					})
				];
		}

	private:
		static FText ResultText(const FTranslationEntry& Item)
		{
			switch (Item.State)
			{
			case ETranslationEntryState::Waiting: return PickText(TEXT("等待结果… | Waiting…"));
			case ETranslationEntryState::Restored: return PickText(TEXT("已去掉译文 | Translation removed"));
			case ETranslationEntryState::Failed: return PickString(Item.Result);
			default: return FText::FromString(Item.Result);
			}
		}

		static TSharedRef<SWidget> MakeCell(const FText& Text, const FSlateColor& Color, const FText& ToolTip)
		{
			return SNew(SBox).Padding(FMargin(4.f, 0.f)).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(Text)
					.ToolTipText(ToolTip)
					.ColorAndOpacity(Color)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				];
		}

		TSharedPtr<FAssetTranslationEntryView> Entry;
	};

	/** Adds one radio entry per value of TEnum to Menu. */
	template <typename TEnum>
	void AddEnumEntries(FMenuBuilder& Menu, TFunction<TEnum()> Get, TFunction<void(TEnum)> Set)
	{
		const UEnum* Enum = StaticEnum<TEnum>();
		for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
		{
			if (Enum->HasMetaData(TEXT("Hidden"), Index))
			{
				continue;
			}
			const TEnum Value = static_cast<TEnum>(Enum->GetValueByIndex(Index));
			Menu.AddMenuEntry(
				EnumDisplayName(Enum, int64(Value)),
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([Set, Value] { Set(Value); }),
					FCanExecuteAction(),
					FIsActionChecked::CreateLambda([Get, Value] { return Get() == Value; })),
				NAME_None,
				EUserInterfaceActionType::RadioButton);
		}
	}

	/** Changes a plugin setting and keeps it, as the settings page would. */
	template <typename TFunc>
	void ChangeSettings(TFunc&& Change)
	{
		ULanguageOneSettings* Settings = GetMutableDefault<ULanguageOneSettings>();
		Change(*Settings);
		Settings->SaveConfig();
	}
}

EAssetRowState FAssetTranslationRow::GetState() const
{
	if (!bSupported)
	{
		return EAssetRowState::Unsupported;
	}
	if (LastOp == EAssetTranslationOp::None)
	{
		return EAssetRowState::Waiting;
	}
	if (bLoadFailed)
	{
		return EAssetRowState::Failed;
	}
	if (LastOp == EAssetTranslationOp::Clear)
	{
		return NumCleared > 0 ? EAssetRowState::Done : EAssetRowState::Nothing;
	}
	if (!Tally.IsValid())
	{
		return EAssetRowState::Done;
	}
	if (LastOp == EAssetTranslationOp::Restore)
	{
		return Tally->NumRestored() > 0 ? EAssetRowState::Done : EAssetRowState::Nothing;
	}
	if (Tally->IsWaiting())
	{
		return EAssetRowState::Working;
	}
	if (Tally->Sent == 0)
	{
		return EAssetRowState::Nothing;
	}
	if (Tally->Failed == 0)
	{
		return EAssetRowState::Done;
	}
	return Tally->Succeeded == 0 ? EAssetRowState::Failed : EAssetRowState::Partial;
}

SAssetTranslationPanel::~SAssetTranslationPanel()
{
	FInternationalization::Get().OnCultureChanged().Remove(CultureChangedHandle);
}

void SAssetTranslationPanel::Construct(const FArguments& InArgs)
{
	// Labels follow a language switch on their own (LiveText); list rows are built once, so build them again.
	CultureChangedHandle = FInternationalization::Get().OnCultureChanged().AddSP(this, &SAssetTranslationPanel::OnCultureChanged);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ MakeTopBar() ]
		+ SVerticalBox::Slot().AutoHeight()[ MakeHowBar() ]
		+ SVerticalBox::Slot().AutoHeight()[ MakeStatusBar() ]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SNew(SWidgetSwitcher)
			.WidgetIndex_Lambda([this] { return Rows.Num() == 0 ? 1 : 0; })
			+ SWidgetSwitcher::Slot()
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				+ SSplitter::Slot().Value(0.6f)[ MakeAssetList() ]
				+ SSplitter::Slot().Value(0.4f)[ MakeEntryList() ]
			]
			+ SWidgetSwitcher::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				MakeEmptyState()
			]
		]
		+ SVerticalBox::Slot().AutoHeight()[ MakeBanner() ]
		+ SVerticalBox::Slot().AutoHeight()[ MakeFooter() ]
	];
}

// ---------------------------------------------------------------- building

TSharedRef<SWidget> SAssetTranslationPanel::MakeTopBar()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(8.f, 8.f, 6.f, 8.f)
		[
			SNew(SComboButton)
			.IsEnabled_Lambda([this] { return !IsWorking(); })
			.ToolTipText_Lambda([this] { return IsWorking() ? PickText(TEXT("正在等翻译结果，完成后再添加 | Waiting for translations; add more when they are done")) : FText::GetEmpty(); })
			.OnGetMenuContent(this, &SAssetTranslationPanel::MakeAddMenu)
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Icons.Plus")).ColorAndOpacity(FSlateColor::UseForeground())
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(LiveText(TEXT("添加 | Add")))
				]
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text_Lambda([this]
			{
				if (Rows.Num() == 0)
				{
					return FText::GetEmpty();
				}
				const int32 Unsupported = Rows.Num() - NumSupported();
				return Unsupported > 0
					? FText::Format(PickText(TEXT("{0} 个资产 · {1} 个不支持 | {0} assets · {1} not supported")), Rows.Num(), Unsupported)
					: FText::Format(PickText(TEXT("{0} 个资产 | {0} assets")), Rows.Num());
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 8.f, 8.f, 8.f)
		[
			SNew(SButton)
			.Text(LiveText(TEXT("设置 | Settings")))
			.ToolTipText(LiveText(TEXT("打开插件设置：密钥、译文位置等 | Open the plugin settings: keys, translation position and more")))
			.OnClicked_Lambda([this] { OpenSettings(); return FReply::Handled(); })
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeAddMenu()
{
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(
		PickText(TEXT("添加内容浏览器里选中的资产 | Add Content Browser Selection")),
		PickText(TEXT("也可以直接把资产从内容浏览器拖到面板里 | You can also drag assets from the Content Browser into the panel")),
		FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::AddContentBrowserSelection)));
	Menu.AddMenuSeparator();
	Menu.AddMenuEntry(
		PickText(TEXT("移除不支持的资产 | Remove Unsupported Assets")),
		FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::RemoveUnsupported),
			FCanExecuteAction::CreateLambda([this] { return NumSupported() < Rows.Num(); })));
	Menu.AddMenuEntry(
		PickText(TEXT("清空列表 | Clear List")),
		FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::ClearList),
			FCanExecuteAction::CreateLambda([this] { return Rows.Num() > 0; })));
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeHowBar()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(10.f, 6.f))
		[
			SNew(SHorizontalBox)
			.IsEnabled_Lambda([this] { return !IsWorking(); })
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock).Text(LiveText(TEXT("翻译成 | Translate to")))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 16.f, 0.f)
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &SAssetTranslationPanel::MakeLanguageMenu)
				.ButtonContent()
				[
					SNew(STextBlock).Text_Lambda([] { return EnumDisplayName(StaticEnum<ETranslateTargetLanguage>(), int64(GetDefault<ULanguageOneSettings>()->TargetLanguage)); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock).Text(LiveText(TEXT("翻译服务 | Service")))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 16.f, 0.f)
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &SAssetTranslationPanel::MakeProviderMenu)
				.ButtonContent()
				[
					SNew(STextBlock).Text_Lambda([] { return EnumDisplayName(StaticEnum<ETranslateProvider>(), int64(GetDefault<ULanguageOneSettings>()->TranslateProvider)); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.Visibility_Lambda([] { return IsFreeService(GetDefault<ULanguageOneSettings>()->TranslateProvider) ? EVisibility::Visible : EVisibility::Collapsed; })
				.ToolTipText(LiveText(TEXT("一个免费服务失败时，自动换下一个免费服务再试 | When a free service fails, try the next free one")))
				.IsChecked_Lambda([] { return GetDefault<ULanguageOneSettings>()->bEnableAutoFallback ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([](ECheckBoxState State)
				{
					ChangeSettings([State](ULanguageOneSettings& Settings) { Settings.bEnableAutoFallback = State == ECheckBoxState::Checked; });
				})
				[
					SNew(STextBlock).Text(LiveText(TEXT("失败时自动换线 | Fall back when it fails")))
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this] { return GetMissingKeyReason().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock)
					.ColorAndOpacity(ColorWarning)
					.Text(this, &SAssetTranslationPanel::GetMissingKeyReason)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SHyperlink)
					.Text(LiveText(TEXT("去设置 | Open Settings")))
					.OnNavigate_Lambda([this] { OpenSettings(); })
				]
			]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeLanguageMenu()
{
	FMenuBuilder Menu(true, nullptr);
	AddEnumEntries<ETranslateTargetLanguage>(Menu,
		[] { return GetDefault<ULanguageOneSettings>()->TargetLanguage; },
		[](ETranslateTargetLanguage Value) { ChangeSettings([Value](ULanguageOneSettings& Settings) { Settings.TargetLanguage = Value; }); });
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeProviderMenu()
{
	FMenuBuilder Menu(true, nullptr);
	AddEnumEntries<ETranslateProvider>(Menu,
		[] { return GetDefault<ULanguageOneSettings>()->TranslateProvider; },
		[](ETranslateProvider Value) { ChangeSettings([Value](ULanguageOneSettings& Settings) { Settings.TranslateProvider = Value; }); });
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeStatusBar()
{
	return SNew(SBox)
		.Visibility_Lambda([this] { return Rows.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
		.Padding(FMargin(10.f, 8.f))
		[
			SNew(SHorizontalBox)
			// Progress of a running translation, counted in texts that came back.
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this] { return IsWorking() ? EVisibility::Visible : EVisibility::Collapsed; })
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(120.f).HeightOverride(6.f)
					[
						SNew(SProgressBar).Percent_Lambda([this] { return GetRunProgress(); })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
					.ColorAndOpacity(ColorInfo)
					.Text_Lambda([this] { return FText::Format(INVTEXT("{0}%"), FMath::FloorToInt(GetRunProgress().Get(0.f) * 100.f)); })
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text(this, &SAssetTranslationPanel::GetHeadline)
				.ToolTipText(this, &SAssetTranslationPanel::GetHeadline)
				.ColorAndOpacity(this, &SAssetTranslationPanel::GetHeadlineColor)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
			[ MakeStateToggle(EAssetRowState::Done, LiveText(TEXT("成功 | Succeeded")), ColorGood) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
			[ MakeStateToggle(EAssetRowState::Failed, LiveText(TEXT("失败 | Failed")), ColorError) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)
			[ MakeStateToggle(EAssetRowState::Unsupported, LiveText(TEXT("不支持 | Unsupported")), ColorIdle) ]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeStateToggle(EAssetRowState State, const TAttribute<FText>& Label, const FLinearColor& Color)
{
	// Failed also counts the assets where only part of the text failed.
	auto Count = [this, State]
	{
		return State == EAssetRowState::Failed
			? CountState(EAssetRowState::Failed) + CountState(EAssetRowState::Partial)
			: CountState(State);
	};
	auto IsActive = [this, State] { return StateFilter.IsSet() && StateFilter.GetValue() == State; };

	return SNew(SCheckBox)
		.Style(FAppStyle::Get(), "DetailsView.SectionButton")
		.IsEnabled_Lambda([Count, IsActive] { return Count() > 0 || IsActive(); })
		.ToolTipText(LiveText(TEXT("只看这一类。再点一次显示全部 | Show only these. Click again to show everything")))
		.IsChecked_Lambda([IsActive] { return IsActive() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([this, State](ECheckBoxState CheckState)
		{
			StateFilter = CheckState == ECheckBoxState::Checked ? TOptional<EAssetRowState>(State) : TOptional<EAssetRowState>();
			RebuildVisibleRows();
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 2.f, 4.f, 2.f)
			[
				SNew(STextBlock).Text(INVTEXT("●")).ColorAndOpacity(Color)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 2.f, 6.f, 2.f)
			[
				SNew(STextBlock).Text_Lambda([Label, Count] { return FText::Format(INVTEXT("{0} {1}"), Label.Get(), Count()); })
			]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeAssetList()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 0.f, 8.f, 6.f)
		[
			SNew(SSearchBox)
			.HintText(LiveText(TEXT("搜索名称、类型或文件夹 | Search name, type or folder")))
			.OnTextChanged_Lambda([this](const FText& Text) { SearchText = Text.ToString(); RebuildVisibleRows(); })
		]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(8.f, 0.f, 8.f, 4.f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(ListView, SListView<FRowPtr>)
				.ListItemsSource(&VisibleRows)
				.SelectionMode(ESelectionMode::Multi)
				.OnGenerateRow(this, &SAssetTranslationPanel::MakeRow)
				.OnSelectionChanged_Lambda([this](FRowPtr, ESelectInfo::Type) { RebuildEntries(); })
				.OnMouseButtonDoubleClick_Lambda([this](FRowPtr Row)
				{
					if (Row.IsValid())
					{
						OpenAsset(*Row);
					}
				})
				.OnContextMenuOpening(this, &SAssetTranslationPanel::MakeContextMenu)
			]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this] { return Rows.Num() > 0 && VisibleRows.Num() == 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text_Lambda([this]
				{
					if (StateFilter.IsSet() && StateFilter.GetValue() == EAssetRowState::Failed && SearchText.IsEmpty())
					{
						return PickText(TEXT("没有失败的资产 | No failed assets"));
					}
					return PickText(TEXT("没有符合条件的资产 | No asset matches"));
				})
			]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeEntryList()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 6.f, 8.f, 4.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text(this, &SAssetTranslationPanel::GetEntriesTitle)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SSegmentedControl<bool>)
				.Visibility_Lambda([this] { return GetEntriesTitle().IsEmpty() ? EVisibility::Hidden : EVisibility::Visible; })
				.Value_Lambda([this] { return bOnlyFailedEntries; })
				.OnValueChanged_Lambda([this](bool bOnlyFailed) { bOnlyFailedEntries = bOnlyFailed; RebuildEntries(); })
				+ SSegmentedControl<bool>::Slot(false).Text(LiveText(TEXT("全部 | All")))
				+ SSegmentedControl<bool>::Slot(true).Text(LiveText(TEXT("只看失败 | Failed Only")))
			]
		]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(8.f, 0.f, 8.f, 4.f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(EntryListView, SListView<FEntryPtr>)
				.Visibility_Lambda([this] { return Entries.Num() > 0 ? EVisibility::Visible : EVisibility::Hidden; })
				.ListItemsSource(&Entries)
				.SelectionMode(ESelectionMode::Multi)
				.OnGenerateRow(this, &SAssetTranslationPanel::MakeEntryRow)
				.OnContextMenuOpening(this, &SAssetTranslationPanel::MakeEntryContextMenu)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column(ColumnStatus).FixedWidth(24.f).DefaultLabel(FText::GetEmpty())
					+ SHeaderRow::Column(ColumnWhere).FillWidth(0.25f).DefaultLabel(LiveText(TEXT("位置 | Where")))
					+ SHeaderRow::Column(ColumnSource).FillWidth(0.375f).DefaultLabel(LiveText(TEXT("原文 | Original")))
					+ SHeaderRow::Column(ColumnResult).FillWidth(0.375f).DefaultLabel(LiveText(TEXT("译文 / 失败原因 | Translation / Why It Failed")))
				)
			]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this] { return Entries.Num() == 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Justification(ETextJustify::Center)
				.WrapTextAt(520.f)
				.Text(this, &SAssetTranslationPanel::GetEntriesPlaceholder)
			]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeEmptyState()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
		[
			SNew(STextBlock)
			.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			.Text(LiveText(TEXT("没有要翻译的资产 | No assets to translate")))
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 14.f, 0.f, 0.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
			.Text(LiveText(TEXT("添加内容浏览器里选中的资产 | Add Content Browser Selection")))
			.OnClicked_Lambda([this] { AddContentBrowserSelection(); return FReply::Handled(); })
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 12.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Justification(ETextJustify::Center)
			.Text(LiveText(TEXT("也可以把资产从内容浏览器拖到这里。 | You can also drag assets here from the Content Browser.\n支持：字符串表、数据表、控件蓝图、蓝图 | Supported: String Table, Data Table, Widget Blueprint, Blueprint")))
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeBanner()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(10.f, 6.f))
		.Visibility_Lambda([this] { return GetBanner() == EBanner::None ? EVisibility::Collapsed : EVisibility::Visible; })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock)
				.Text(INVTEXT("●"))
				.ColorAndOpacity_Lambda([this]
				{
					const EBanner Banner = GetBanner();
					return FSlateColor(Banner == EBanner::AllFailed ? ColorError : Banner == EBanner::SaveIncomplete ? ColorWarning : ColorGood);
				})
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text_Lambda([this]
				{
					const FTranslationTally Sum = SumTallies();
					switch (GetBanner())
					{
					case EBanner::AllFailed:
						return FText::Format(PickText(TEXT("全部失败：{0}。检查网络，或在上方换一个翻译服务 | Everything failed: {0}. Check the network, or pick another service above")), ReasonLine(Sum.LastError));
					case EBanner::Unsaved:
						return Sum.Failed > 0 && LastRunOp == EAssetTranslationOp::Translate
							? FText::Format(PickText(TEXT("资产已修改，还没有保存。其中 {0} 条失败：{1} | The assets are changed but not saved yet. {0} failed: {1}")), Sum.Failed, ReasonLine(Sum.LastError))
							: PickText(TEXT("资产已修改，还没有保存 | The assets are changed but not saved yet"));
					case EBanner::SaveIncomplete:
						return FText::Format(PickText(TEXT("有 {0} 个资产没有保存 | {0} assets are not saved")), UnsavedPackages().Num());
					default:
						return FText::GetEmpty();
					}
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f)
			[
				SNew(SButton)
				.Visibility_Lambda([this] { return GetBanner() == EBanner::AllFailed ? EVisibility::Collapsed : EVisibility::Visible; })
				.Text_Lambda([this] { return GetBanner() == EBanner::SaveIncomplete ? PickText(TEXT("再试一次 | Try Again")) : PickText(TEXT("保存这些资产 | Save These Assets")); })
				.ToolTipText(LiveText(TEXT("保存这次改过的资产，需要时会先签出 | Save the assets changed here, checking them out first when needed")))
				.OnClicked_Lambda([this] { SaveModifiedAssets(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.Text(LiveText(TEXT("知道了 | Dismiss")))
				.OnClicked_Lambda([this] { bBannerDismissed = true; return FReply::Handled(); })
			]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeFooter()
{
	auto CanAct = [this] { return NumSupported() > 0 && !IsWorking(); };
	auto WhyNot = [this]
	{
		if (IsWorking())
		{
			return PickText(TEXT("正在等翻译结果 | Waiting for translations"));
		}
		return NumSupported() == 0 ? PickText(TEXT("列表里没有能翻译的资产 | There is no asset in the list that can be translated")) : FText::GetEmpty();
	};

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(10.f, 8.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text(this, &SAssetTranslationPanel::GetFooterText)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SComboButton)
			.IsEnabled_Lambda(CanAct)
			.ToolTipText_Lambda(WhyNot)
			.OnGetMenuContent(this, &SAssetTranslationPanel::MakeMoreMenu)
			.ButtonContent()
			[
				SNew(STextBlock).Text(LiveText(TEXT("更多 | More")))
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 8.f, 0.f, 8.f)
		[
			SNew(SButton)
			.Text(LiveText(TEXT("还原 | Restore")))
			.ToolTipText_Lambda([WhyNot]
			{
				const FText Reason = WhyNot();
				return Reason.IsEmpty() ? PickText(TEXT("去掉译文、恢复原文；没翻译过的文本不动 | Remove the translation and bring back the original; untranslated text is left alone")) : Reason;
			})
			.IsEnabled_Lambda(CanAct)
			.OnClicked_Lambda([this] { Run(EAssetTranslationOp::Restore); return FReply::Handled(); })
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 8.f, 0.f, 8.f)
		[
			SNew(SButton)
			.Visibility_Lambda([this]
			{
				// When every asset failed, retrying them is the same as Translate.
				const int32 Failed = RowsWithFailures().Num();
				return LastRunOp == EAssetTranslationOp::Translate && !IsWorking() && Failed > 0 && Failed < NumSupported() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([this] { return FText::Format(PickText(TEXT("重新翻译失败的 ({0}) | Retranslate Failed ({0})")), RowsWithFailures().Num()); })
			.ToolTipText_Lambda([this]
			{
				const FText Blocker = GetTranslateBlocker();
				return Blocker.IsEmpty() ? PickText(TEXT("把有失败的资产整个重新翻译一遍 | Translate the assets that had failures again, all of their text")) : Blocker;
			})
			.IsEnabled_Lambda([this] { return GetTranslateBlocker().IsEmpty(); })
			.OnClicked_Lambda([this] { StartTranslate(true); return FReply::Handled(); })
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 8.f, 8.f, 8.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
			.Text_Lambda([this]
			{
				return NumSupported() > 0
					? FText::Format(PickText(TEXT("翻译 {0} 个资产 | Translate {0} Assets")), NumSupported())
					: PickText(TEXT("翻译 | Translate"));
			})
			.ToolTipText_Lambda([this]
			{
				const FText Blocker = GetTranslateBlocker();
				return Blocker.IsEmpty() ? PickText(TEXT("从原文翻译每条文本，写在原文旁边；已有的译文会被替换 | Translate every text from its original and write it next to it; existing translations are replaced")) : Blocker;
			})
			.IsEnabled_Lambda([this] { return GetTranslateBlocker().IsEmpty(); })
			.OnClicked_Lambda([this] { StartTranslate(false); return FReply::Handled(); })
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeMoreMenu()
{
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(
		PickText(TEXT("清除原文… | Clear Original…")),
		PickText(TEXT("只保留译文，原文删除后不能再还原 | Keep only the translation. The original cannot be restored afterwards")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::ConfirmAndClearOriginal)));
	return Menu.MakeWidget();
}

TSharedRef<ITableRow> SAssetTranslationPanel::MakeRow(FRowPtr Row, const TSharedRef<STableViewBase>& Owner)
{
	const UClass* AssetClass = Row->Asset.GetClass();
	const FSlateBrush* ClassIcon = AssetClass ? FSlateIconFinder::FindIconForClass(AssetClass).GetIcon() : nullptr;
	const float RowOpacity = Row->bSupported ? 1.f : 0.45f;
	const FLinearColor Dimmed(1.f, 1.f, 1.f, RowOpacity);

	return SNew(STableRow<FRowPtr>, Owner)
		.Padding(FMargin(0.f, 3.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 8.f, 0.f)
			[
				MakeStatusDot(
					[Row] { return Row->GetState() == EAssetRowState::Working; },
					[Row] { return FSlateColor(StateColor(Row->GetState())); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SImage)
				.Image(ClassIcon)
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
				.ColorAndOpacity(Dimmed)
				.Visibility(ClassIcon ? EVisibility::Visible : EVisibility::Collapsed)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromName(Row->Asset.AssetName))
				.ColorAndOpacity(Dimmed)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.f, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(Row->TypeName)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(14.f, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([Row] { return RowResultText(*Row); })
				.ToolTipText_Lambda([Row]
				{
					const bool bHasError = Row->Tally.IsValid() && !Row->Tally->LastError.IsEmpty();
					return bHasError ? PickString(Row->Tally->LastError) : RowResultText(*Row);
				})
				.ColorAndOpacity_Lambda([Row]
				{
					const EAssetRowState State = Row->GetState();
					return State == EAssetRowState::Waiting || State == EAssetRowState::Unsupported || State == EAssetRowState::Nothing
						? FSlateColor::UseSubduedForeground()
						: FSlateColor(StateColor(State));
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.f, 0.f, 8.f, 0.f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(FText::FromName(Row->Asset.PackagePath))
			]
		];
}

TSharedRef<ITableRow> SAssetTranslationPanel::MakeEntryRow(FEntryPtr Entry, const TSharedRef<STableViewBase>& Owner)
{
	return SNew(SEntryRow, Owner, Entry);
}

TSharedPtr<SWidget> SAssetTranslationPanel::MakeContextMenu()
{
	const TArray<FRowPtr> Selected = ListView->GetSelectedItems();
	if (Selected.Num() == 0)
	{
		return nullptr;
	}

	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(
		PickText(TEXT("打开 | Open")),
		FText::GetEmpty(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
		FUIAction(FExecuteAction::CreateLambda([this, Selected] { for (const FRowPtr& Row : Selected) { OpenAsset(*Row); } })));
	Menu.AddMenuEntry(
		PickText(TEXT("在内容浏览器中显示 | Show in Content Browser")),
		FText::GetEmpty(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.BrowseContent"),
		FUIAction(FExecuteAction::CreateLambda([this, Selected] { ShowInContentBrowser(Selected); })));
	Menu.AddMenuSeparator();
	Menu.AddMenuEntry(
		PickText(TEXT("从列表移除 | Remove from List")),
		PickText(TEXT("也可以按 Delete | You can also press Delete")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::RemoveSelected),
			FCanExecuteAction::CreateLambda([this] { return !IsWorking(); })));
	return Menu.MakeWidget();
}

TSharedPtr<SWidget> SAssetTranslationPanel::MakeEntryContextMenu()
{
	const TArray<FEntryPtr> Selected = EntryListView->GetSelectedItems();
	if (Selected.Num() == 0)
	{
		return nullptr;
	}

	auto Copy = [Selected](TFunction<FString(const FTranslationEntry&)> Field)
	{
		TArray<FString> Lines;
		for (const FEntryPtr& Entry : Selected)
		{
			Lines.Add(Field(Entry->Get()));
		}
		FPlatformApplicationMisc::ClipboardCopy(*FString::Join(Lines, TEXT("\n")));
	};
	const bool bAnyTranslated = Selected.ContainsByPredicate([](const FEntryPtr& Entry) { return Entry->Get().State == ETranslationEntryState::Translated; });
	const bool bAnyFailed = Selected.ContainsByPredicate([](const FEntryPtr& Entry) { return Entry->Get().State == ETranslationEntryState::Failed; });

	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(
		PickText(TEXT("复制原文 | Copy Original")),
		FText::GetEmpty(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
		FUIAction(FExecuteAction::CreateLambda([Copy] { Copy([](const FTranslationEntry& Entry) { return Entry.Source; }); })));
	if (bAnyTranslated)
	{
		Menu.AddMenuEntry(
			PickText(TEXT("复制译文 | Copy Translation")),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([Copy] { Copy([](const FTranslationEntry& Entry) { return Entry.State == ETranslationEntryState::Translated ? Entry.Result : FString(); }); })));
	}
	if (bAnyFailed)
	{
		Menu.AddMenuEntry(
			PickText(TEXT("复制失败原因 | Copy Why It Failed")),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([Copy] { Copy([](const FTranslationEntry& Entry) { return Entry.State == ETranslationEntryState::Failed ? LanguageOneText::Pick(Entry.Result) : FString(); }); })));
	}
	return Menu.MakeWidget();
}

// ---------------------------------------------------------------- state

void SAssetTranslationPanel::SetAssets(const TArray<FAssetData>& Assets)
{
	if (IsWorking())
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("正在翻译，完成后再添加 | Translation is running; add assets when it is done"));
		return;
	}
	Rows.Reset();
	LastRunOp = EAssetTranslationOp::None;
	StateFilter.Reset();
	bBannerDismissed = false;
	bSaveAttempted = false;
	AddAssets(Assets);
}

void SAssetTranslationPanel::AddAssets(const TArray<FAssetData>& Assets)
{
	if (IsWorking())
	{
		return;
	}
	for (const FAssetData& Asset : Assets)
	{
		const bool bKnown = Rows.ContainsByPredicate([&Asset](const FRowPtr& Row) { return Row->Asset.PackageName == Asset.PackageName && Row->Asset.AssetName == Asset.AssetName; });
		if (!bKnown && Asset.IsValid())
		{
			const FRowPtr Row = MakeShared<FAssetTranslationRow>();
			Row->Asset = Asset;
			Row->bSupported = FAssetTranslator::CanTranslateAsset(Asset);
			Row->TypeName = AssetTypeName(Asset);
			Rows.Add(Row);
		}
	}
	// Translatable assets first, the rest greyed out at the bottom.
	Rows.StableSort([](const FRowPtr& A, const FRowPtr& B) { return A->bSupported && !B->bSupported; });
	RebuildVisibleRows();
}

void SAssetTranslationPanel::OnCultureChanged()
{
	for (const FRowPtr& Row : Rows)
	{
		Row->TypeName = AssetTypeName(Row->Asset);
	}
	if (ListView.IsValid())
	{
		ListView->RebuildList();
	}
	if (EntryListView.IsValid())
	{
		EntryListView->RebuildList();
	}
}

void SAssetTranslationPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Replies arrive on their own; refresh the lists only when one did.
	const int64 Signature = ComputeChangeSignature();
	if (Signature != LastChangeSignature)
	{
		LastChangeSignature = Signature;
		RebuildVisibleRows();
		RebuildEntries();
	}
}

int64 SAssetTranslationPanel::ComputeChangeSignature() const
{
	int64 Signature = Rows.Num();
	for (const FRowPtr& Row : Rows)
	{
		if (Row->Tally.IsValid())
		{
			Signature = Signature * 31 + Row->Tally->Entries.Num();
			Signature = Signature * 31 + Row->Tally->Succeeded;
			Signature = Signature * 31 + Row->Tally->Failed;
		}
	}
	return Signature;
}

void SAssetTranslationPanel::RebuildVisibleRows()
{
	VisibleRows.Reset();
	for (const FRowPtr& Row : Rows)
	{
		if (PassesFilter(*Row))
		{
			VisibleRows.Add(Row);
		}
	}
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void SAssetTranslationPanel::RebuildEntries()
{
	Entries.Reset();
	const TArray<FRowPtr> Selected = ListView.IsValid() ? ListView->GetSelectedItems() : TArray<FRowPtr>();
	if (Selected.Num() == 1 && Selected[0]->Tally.IsValid() && Selected[0]->LastOp != EAssetTranslationOp::Clear)
	{
		const TSharedPtr<FTranslationTally>& Tally = Selected[0]->Tally;
		for (int32 Index = 0; Index < Tally->Entries.Num(); ++Index)
		{
			if (!bOnlyFailedEntries || Tally->Entries[Index].State == ETranslationEntryState::Failed)
			{
				const FEntryPtr View = MakeShared<FAssetTranslationEntryView>();
				View->Tally = Tally;
				View->Index = Index;
				Entries.Add(View);
			}
		}
	}
	if (EntryListView.IsValid())
	{
		EntryListView->RequestListRefresh();
	}
}

bool SAssetTranslationPanel::PassesFilter(const FAssetTranslationRow& Row) const
{
	if (StateFilter.IsSet())
	{
		const EAssetRowState State = Row.GetState();
		const EAssetRowState Wanted = StateFilter.GetValue();
		const bool bMatches = Wanted == EAssetRowState::Failed
			? State == EAssetRowState::Failed || State == EAssetRowState::Partial
			: State == Wanted;
		if (!bMatches)
		{
			return false;
		}
	}
	if (SearchText.IsEmpty())
	{
		return true;
	}
	// FString::Contains ignores case by default.
	return Row.Asset.AssetName.ToString().Contains(SearchText)
		|| Row.Asset.PackagePath.ToString().Contains(SearchText)
		|| Row.TypeName.ToString().Contains(SearchText)
		|| LanguageOneAssetDataHelper::GetAssetClassName(Row.Asset).Contains(SearchText);
}

bool SAssetTranslationPanel::IsWorking() const
{
	return Rows.ContainsByPredicate([](const FRowPtr& Row) { return Row->GetState() == EAssetRowState::Working; });
}

int32 SAssetTranslationPanel::NumSupported() const
{
	return Rows.FilterByPredicate([](const FRowPtr& Row) { return Row->bSupported; }).Num();
}

int32 SAssetTranslationPanel::CountState(EAssetRowState State) const
{
	return Rows.FilterByPredicate([State](const FRowPtr& Row) { return Row->GetState() == State; }).Num();
}

TArray<SAssetTranslationPanel::FRowPtr> SAssetTranslationPanel::RowsWithFailures() const
{
	return Rows.FilterByPredicate([](const FRowPtr& Row)
	{
		const EAssetRowState State = Row->GetState();
		return Row->LastOp == EAssetTranslationOp::Translate && (State == EAssetRowState::Failed || State == EAssetRowState::Partial);
	});
}

FTranslationTally SAssetTranslationPanel::SumTallies() const
{
	FTranslationTally Sum;
	for (const FRowPtr& Row : Rows)
	{
		if (Row->Tally.IsValid())
		{
			Sum.Sent += Row->Tally->Sent;
			Sum.Succeeded += Row->Tally->Succeeded;
			Sum.Failed += Row->Tally->Failed;
			if (!Row->Tally->LastError.IsEmpty())
			{
				Sum.LastError = Row->Tally->LastError;
			}
		}
		if (Row->bLoadFailed)
		{
			Sum.Failed++;
			Sum.LastError = TEXT("无法加载资产 | Could not load the asset");
		}
	}
	return Sum;
}

int32 SAssetTranslationPanel::SumRestored() const
{
	int32 Restored = 0;
	for (const FRowPtr& Row : Rows)
	{
		Restored += Row->Tally.IsValid() ? Row->Tally->NumRestored() : 0;
	}
	return Restored;
}

TArray<UPackage*> SAssetTranslationPanel::UnsavedPackages() const
{
	TArray<UPackage*> Packages;
	for (const FRowPtr& Row : Rows)
	{
		if (Row->LastOp == EAssetTranslationOp::None)
		{
			continue;
		}
		UPackage* Package = FindPackage(nullptr, *Row->Asset.PackageName.ToString());
		if (Package && Package->IsDirty())
		{
			Packages.Add(Package);
		}
	}
	return Packages;
}

SAssetTranslationPanel::EBanner SAssetTranslationPanel::GetBanner() const
{
	if (bBannerDismissed || LastRunOp == EAssetTranslationOp::None || IsWorking())
	{
		return EBanner::None;
	}
	const FTranslationTally Sum = SumTallies();
	if (LastRunOp == EAssetTranslationOp::Translate && Sum.Failed > 0 && Sum.Succeeded == 0)
	{
		return EBanner::AllFailed;
	}
	if (UnsavedPackages().Num() > 0)
	{
		return bSaveAttempted ? EBanner::SaveIncomplete : EBanner::Unsaved;
	}
	return EBanner::None;
}

TOptional<float> SAssetTranslationPanel::GetRunProgress() const
{
	const FTranslationTally Sum = SumTallies();
	if (Sum.Sent == 0)
	{
		return TOptional<float>();
	}
	return float(Sum.Succeeded + Sum.Failed) / float(Sum.Sent);
}

FText SAssetTranslationPanel::GetHeadline() const
{
	if (NumSupported() == 0)
	{
		return PickText(TEXT("列表里没有能翻译的资产 | There is no asset in the list that can be translated"));
	}

	const FTranslationTally Sum = SumTallies();
	switch (LastRunOp)
	{
	case EAssetTranslationOp::None:
		return FText::Format(PickText(TEXT("{0} 个资产可以翻译 | {0} assets can be translated")), NumSupported());

	case EAssetTranslationOp::Translate:
		if (IsWorking())
		{
			return FText::Format(PickText(TEXT("正在翻译 {0} / {1} 条 | Translating {0} / {1} texts")), Sum.Succeeded + Sum.Failed, Sum.Sent);
		}
		if (Sum.Sent == 0 && Sum.Failed == 0)
		{
			return PickText(TEXT("这些资产里没有找到要翻译的文本 | No text to translate in these assets"));
		}
		if (Sum.Failed == 0)
		{
			return FText::Format(PickText(TEXT("{0} 条已翻译 | {0} texts translated")), Sum.Succeeded);
		}
		if (Sum.Succeeded == 0)
		{
			return FText::Format(PickText(TEXT("{0} 条全部失败：{1} | All {0} failed: {1}")), Sum.Failed, ReasonLine(Sum.LastError));
		}
		return FText::Format(PickText(TEXT("{0} 条已翻译，{1} 条失败 | {0} translated, {1} failed")), Sum.Succeeded, Sum.Failed);

	case EAssetTranslationOp::Restore:
	{
		const int32 Restored = SumRestored();
		return Restored > 0
			? FText::Format(PickText(TEXT("已还原 {0} 条 | {0} texts restored")), Restored)
			: PickText(TEXT("没有找到可以还原的译文 | No translation found to restore"));
	}

	case EAssetTranslationOp::Clear:
	{
		int32 Cleared = 0;
		for (const FRowPtr& Row : Rows)
		{
			Cleared += Row->LastOp == EAssetTranslationOp::Clear ? Row->NumCleared : 0;
		}
		return Cleared > 0
			? FText::Format(PickText(TEXT("已清除 {0} 条原文 | Original cleared from {0} {0}|plural(one=text,other=texts)")), Cleared)
			: PickText(TEXT("没有带译文的文本，什么都没改 | No translated text found; nothing changed"));
	}
	}
	return FText::GetEmpty();
}

FSlateColor SAssetTranslationPanel::GetHeadlineColor() const
{
	if (NumSupported() == 0 || LastRunOp == EAssetTranslationOp::None)
	{
		return NumSupported() == 0 ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
	}
	if (IsWorking())
	{
		return FSlateColor(ColorInfo);
	}
	const FTranslationTally Sum = SumTallies();
	switch (LastRunOp)
	{
	case EAssetTranslationOp::Translate:
		if (Sum.Sent == 0 && Sum.Failed == 0)
		{
			return FSlateColor::UseSubduedForeground();
		}
		return FSlateColor(Sum.Failed == 0 ? ColorGood : Sum.Succeeded == 0 ? ColorError : ColorWarning);
	case EAssetTranslationOp::Restore:
		return SumRestored() > 0 ? FSlateColor(ColorGood) : FSlateColor::UseSubduedForeground();
	case EAssetTranslationOp::Clear:
		return CountState(EAssetRowState::Done) > 0 ? FSlateColor(ColorGood) : FSlateColor::UseSubduedForeground();
	default:
		return FSlateColor(ColorGood);
	}
}

FText SAssetTranslationPanel::GetFooterText() const
{
	if (Rows.Num() == 0)
	{
		return FText::GetEmpty();
	}
	if (IsWorking())
	{
		return PickText(TEXT("结果正在返回，可以继续做别的事 | Results are coming in; you can keep working"));
	}
	return PickText(TEXT("双击打开资产，右键查看更多 | Double-click to open an asset, right-click for more"));
}

FText SAssetTranslationPanel::GetEntriesTitle() const
{
	const TArray<FRowPtr> Selected = ListView.IsValid() ? ListView->GetSelectedItems() : TArray<FRowPtr>();
	if (Selected.Num() != 1 || !Selected[0]->Tally.IsValid() || Selected[0]->LastOp == EAssetTranslationOp::Clear)
	{
		return FText::GetEmpty();
	}
	return FText::Format(PickText(TEXT("{0} 的 {1} 条文本 | {1} texts of {0}")), FText::FromName(Selected[0]->Asset.AssetName), Selected[0]->Tally->Entries.Num());
}

FText SAssetTranslationPanel::GetEntriesPlaceholder() const
{
	const TArray<FRowPtr> Selected = ListView.IsValid() ? ListView->GetSelectedItems() : TArray<FRowPtr>();
	if (Selected.Num() == 0)
	{
		return PickText(TEXT("选中一个资产，查看它的每条文本 | Select an asset to see each of its texts"));
	}
	if (Selected.Num() > 1)
	{
		return FText::Format(PickText(TEXT("选中了 {0} 个资产，选一个查看明细 | {0} assets selected; select one to see its texts")), Selected.Num());
	}
	const FAssetTranslationRow& Row = *Selected[0];
	if (!Row.bSupported)
	{
		return PickText(TEXT("不支持这类资产：材质、贴图、网格体等没有可翻译的文本 | This asset type is not supported: materials, textures, meshes and the like have no text to translate"));
	}
	if (Row.LastOp == EAssetTranslationOp::None)
	{
		return PickText(TEXT("翻译后这里会列出每条文本的结果 | After translating, each text and its result is listed here"));
	}
	if (Row.bLoadFailed)
	{
		return PickText(TEXT("无法加载资产 | Could not load the asset"));
	}
	if (Row.LastOp == EAssetTranslationOp::Clear)
	{
		return PickText(TEXT("清除原文只显示资产级结果 | Clear Original shows a result per asset only"));
	}
	if (bOnlyFailedEntries && Row.Tally.IsValid() && Row.Tally->Entries.Num() > 0)
	{
		return PickText(TEXT("没有失败的文本 | No failed texts"));
	}
	return Row.LastOp == EAssetTranslationOp::Restore
		? PickText(TEXT("没有可以还原的译文 | No translation to restore"))
		: PickText(TEXT("没有找到要翻译的文本 | No text to translate"));
}

FText SAssetTranslationPanel::GetTranslateBlocker() const
{
	if (IsWorking())
	{
		return PickText(TEXT("正在等翻译结果 | Waiting for translations"));
	}
	if (NumSupported() == 0)
	{
		return PickText(TEXT("列表里没有能翻译的资产 | There is no asset in the list that can be translated"));
	}
	return GetMissingKeyReason();
}

FText SAssetTranslationPanel::GetMissingKeyReason() const
{
	const ULanguageOneSettings* Settings = GetDefault<ULanguageOneSettings>();
	switch (Settings->TranslateProvider)
	{
	case ETranslateProvider::Baidu:
		return Settings->BaiduAppId.IsEmpty() || Settings->BaiduSecretKey.IsEmpty()
			? PickText(TEXT("百度翻译需要先填写 APP ID 和密钥 | Baidu needs an APP ID and key first")) : FText::GetEmpty();
	case ETranslateProvider::Google:
		return Settings->GoogleApiKey.IsEmpty()
			? PickText(TEXT("Google 翻译需要先填写 API Key | Google needs an API key first")) : FText::GetEmpty();
	case ETranslateProvider::Custom:
		return Settings->CustomApiUrl.IsEmpty()
			? PickText(TEXT("自定义 API 需要先填写地址 | The custom API needs a URL first")) : FText::GetEmpty();
	default:
		return FText::GetEmpty();
	}
}

// ---------------------------------------------------------------- actions

void SAssetTranslationPanel::AddContentBrowserSelection()
{
	TArray<FAssetData> Selected;
	FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().GetSelectedAssets(Selected);
	if (Selected.Num() == 0)
	{
		FAssetTranslatorUI::ShowInfoNotification(TEXT("内容浏览器里没有选中资产 | Nothing is selected in the Content Browser"));
		return;
	}
	AddAssets(Selected);
}

void SAssetTranslationPanel::RemoveUnsupported()
{
	Rows.RemoveAll([](const FRowPtr& Row) { return !Row->bSupported; });
	RebuildVisibleRows();
	RebuildEntries();
}

void SAssetTranslationPanel::ClearList()
{
	if (IsWorking())
	{
		return;
	}
	Rows.Reset();
	LastRunOp = EAssetTranslationOp::None;
	StateFilter.Reset();
	bBannerDismissed = false;
	bSaveAttempted = false;
	RebuildVisibleRows();
	RebuildEntries();
}

void SAssetTranslationPanel::RemoveSelected()
{
	if (IsWorking())
	{
		return;
	}
	const TArray<FRowPtr> Selected = ListView->GetSelectedItems();
	Rows.RemoveAll([&Selected](const FRowPtr& Row) { return Selected.Contains(Row); });
	ListView->ClearSelection();
	RebuildVisibleRows();
	RebuildEntries();
}

void SAssetTranslationPanel::StartTranslate(bool bOnlyFailed)
{
	const TArray<FRowPtr> Targets = bOnlyFailed ? RowsWithFailures() : TArray<FRowPtr>();
	const int32 Count = bOnlyFailed ? Targets.Num() : NumSupported();
	if (GetDefault<ULanguageOneSettings>()->bConfirmBeforeAssetTranslation && !FAssetTranslatorUI::ConfirmTranslate(Count))
	{
		return;
	}
	Run(EAssetTranslationOp::Translate, bOnlyFailed ? &Targets : nullptr);
}

void SAssetTranslationPanel::Run(EAssetTranslationOp Op, const TArray<FRowPtr>* OnlyRows)
{
	if (IsWorking())
	{
		return;
	}
	LastRunOp = Op;
	bBannerDismissed = false;
	bSaveAttempted = false;
	for (const FRowPtr& Row : Rows)
	{
		if (!Row->bSupported || (OnlyRows && !OnlyRows->Contains(Row)))
		{
			continue;
		}
		Row->LastOp = Op;
		Row->bLoadFailed = false;
		Row->NumCleared = 0;
		Row->Tally = MakeShared<FTranslationTally>();

		// Every request sent inside this scope reports back to this row, however late its answer comes.
		FScopedTranslationTally Scope(Row->Tally);
		bool bLoaded = false;
		if (Op == EAssetTranslationOp::Translate)
		{
			bLoaded = FAssetTranslator::TranslateAsset(Row->Asset);
		}
		else if (Op == EAssetTranslationOp::Restore)
		{
			bLoaded = FAssetTranslator::RestoreAsset(Row->Asset);
		}
		else if (Op == EAssetTranslationOp::Clear)
		{
			bLoaded = FAssetTranslator::ClearOriginalAsset(Row->Asset, Row->NumCleared);
		}
		Row->bLoadFailed = !bLoaded;
	}
	RebuildVisibleRows();
	RebuildEntries();
}

void SAssetTranslationPanel::ConfirmAndClearOriginal()
{
	if (FAssetTranslatorUI::ConfirmClearOriginal(NumSupported()))
	{
		Run(EAssetTranslationOp::Clear);
	}
}

void SAssetTranslationPanel::SaveModifiedAssets()
{
	const TArray<UPackage*> Packages = UnsavedPackages();
	if (Packages.Num() > 0)
	{
		FEditorFileUtils::PromptForCheckoutAndSave(Packages, true, false);
	}
	bSaveAttempted = true;
}

void SAssetTranslationPanel::OpenAsset(const FAssetTranslationRow& Row) const
{
	UAssetEditorSubsystem* Editors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (UObject* Object = Editors ? Row.Asset.GetAsset() : nullptr)
	{
		Editors->OpenEditorForAsset(Object);
	}
}

void SAssetTranslationPanel::ShowInContentBrowser(const TArray<FRowPtr>& InRows) const
{
	if (!GEditor)
	{
		return;
	}
	TArray<FAssetData> Assets;
	for (const FRowPtr& Row : InRows)
	{
		Assets.Add(Row->Asset);
	}
	GEditor->SyncBrowserToObjects(Assets);
}

void SAssetTranslationPanel::OpenSettings() const
{
	FModuleManager::LoadModuleChecked<ISettingsModule>("Settings").ShowViewer("Editor", "Plugins", "LanguageOne");
}

FReply SAssetTranslationPanel::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Delete && ListView.IsValid() && ListView->GetNumItemsSelected() > 0 && !IsWorking())
	{
		RemoveSelected();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SAssetTranslationPanel::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	return DragDropEvent.GetOperationAs<FAssetDragDropOp>().IsValid() && !IsWorking() ? FReply::Handled() : FReply::Unhandled();
}

FReply SAssetTranslationPanel::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (const TSharedPtr<FAssetDragDropOp> Op = DragDropEvent.GetOperationAs<FAssetDragDropOp>())
	{
		AddAssets(Op->GetAssets());
		return FReply::Handled();
	}
	return FReply::Unhandled();
}
