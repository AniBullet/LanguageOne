// Copyright Epic Games, Inc. All Rights Reserved.

#include "SAssetTranslationPanel.h"

#include "AssetTranslator.h"
#include "AssetTranslatorUI.h"
#include "ContentBrowserModule.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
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
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

using LanguageOneText::PickText;

namespace
{
	// Same palette as Asset Doctor One, so the two tools read alike.
	const FLinearColor ColorGood(0.37f, 0.85f, 0.48f);
	const FLinearColor ColorWarning(1.f, 0.6f, 0.3f);
	const FLinearColor ColorError(1.f, 0.37f, 0.37f);
	const FLinearColor ColorInfo(0.44f, 0.7f, 1.f);
	const FLinearColor ColorIdle(0.4f, 0.4f, 0.4f);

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
			return Row.bClearSkipped
				? PickText(TEXT("这类资产还不能清除原文 | Clearing the original is not available for this type yet"))
				: PickText(TEXT("已清除原文 | Original text cleared"));
		}
		if (Row.LastOp == EAssetTranslationOp::Restore)
		{
			return PickText(TEXT("已还原 | Restored"));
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
		return bClearSkipped ? EAssetRowState::Partial : EAssetRowState::Done;
	}
	if (!Tally.IsValid())
	{
		return EAssetRowState::Done;
	}
	if (Tally->IsWaiting())
	{
		return EAssetRowState::Working;
	}
	if (LastOp == EAssetTranslationOp::Translate && Tally->Sent == 0)
	{
		return EAssetRowState::Nothing;
	}
	if (Tally->Failed == 0)
	{
		return EAssetRowState::Done;
	}
	return Tally->Succeeded == 0 ? EAssetRowState::Failed : EAssetRowState::Partial;
}

void SAssetTranslationPanel::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ MakeTopBar() ]
		+ SVerticalBox::Slot().AutoHeight()[ MakeSummaryBar() ]
		+ SVerticalBox::Slot().AutoHeight()[ MakeFilterBar() ]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(8.f, 0.f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(ListView, SListView<FRowPtr>)
				.ListItemsSource(&VisibleRows)
				.SelectionMode(ESelectionMode::Multi)
				.OnGenerateRow(this, &SAssetTranslationPanel::MakeRow)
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
			.OnGetMenuContent(this, &SAssetTranslationPanel::MakeAddMenu)
			.ButtonContent()
			[
				SNew(STextBlock).Text(PickText(TEXT("添加 | Add")))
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
					? FText::Format(PickText(TEXT("{0} 个资产，其中 {1} 个不支持 | {0} assets, {1} not supported")), Rows.Num(), Unsupported)
					: FText::Format(PickText(TEXT("{0} 个资产 | {0} assets")), Rows.Num());
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 8.f, 8.f, 8.f)
		[
			SNew(SButton)
			.Text(PickText(TEXT("设置 | Settings")))
			.ToolTipText(PickText(TEXT("打开 编辑器偏好设置 > 插件 > LanguageOne：翻译服务、目标语言、译文位置 | Open Editor Preferences > Plugins > LanguageOne: service, target language, layout")))
			.OnClicked_Lambda([this] { OpenSettings(); return FReply::Handled(); })
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeAddMenu()
{
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(
		PickText(TEXT("内容浏览器里选中的资产 | Content Browser Selection")),
		PickText(TEXT("把内容浏览器里当前选中的资产加进列表。也可以直接把资产拖到这里。 | Add the assets selected in the Content Browser. You can also drag assets here.")),
		FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::AddContentBrowserSelection)));
	Menu.AddMenuSeparator();
	Menu.AddMenuEntry(
		PickText(TEXT("移除不支持的资产 | Remove Unsupported")),
		FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::RemoveUnsupported),
			FCanExecuteAction::CreateLambda([this] { return NumSupported() < Rows.Num(); })));
	Menu.AddMenuEntry(
		PickText(TEXT("清空列表 | Clear List")),
		FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::ClearList),
			FCanExecuteAction::CreateLambda([this] { return Rows.Num() > 0 && !IsWorking(); })));
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeSummaryBar()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(10.f, 8.f))
		.Visibility_Lambda([this] { return Rows.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(SHorizontalBox)
			// Progress of the last translation run, counted in texts that came back.
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
			[
				SNew(SVerticalBox)
				.Visibility_Lambda([this] { return GetRunProgress().IsSet() ? EVisibility::Visible : EVisibility::Collapsed; })
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
					.Text_Lambda([this] { return FText::Format(INVTEXT("{0}%"), FMath::FloorToInt(GetRunProgress().Get(0.f) * 100.f)); })
					.ColorAndOpacity_Lambda([this]
					{
						if (IsWorking())
						{
							return FSlateColor(ColorInfo);
						}
						const FTranslationTally Sum = SumTallies();
						return FSlateColor(Sum.Failed == 0 ? ColorGood : Sum.Succeeded == 0 ? ColorError : ColorWarning);
					})
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).WidthOverride(64.f).HeightOverride(4.f)
					[
						SNew(SProgressBar)
						.Percent_Lambda([this] { return GetRunProgress(); })
					]
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
					.Text(this, &SAssetTranslationPanel::GetHeadline)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(this, &SAssetTranslationPanel::GetSubline)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
			[ MakeStateToggle(EAssetRowState::Done, PickText(TEXT("完成 | Done")), ColorGood) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
			[ MakeStateToggle(EAssetRowState::Failed, PickText(TEXT("失败 | Failed")), ColorError) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
			[ MakeStateToggle(EAssetRowState::Unsupported, PickText(TEXT("不支持 | Unsupported")), ColorIdle) ]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeStateToggle(EAssetRowState State, const FText& Label, const FLinearColor& Color)
{
	return SNew(SCheckBox)
		.Style(FAppStyle::Get(), "DetailsView.SectionButton")
		.ToolTipText(PickText(TEXT("只看这一类。再点一次显示全部。 | Show only these. Click again to show everything.")))
		.IsChecked_Lambda([this, State] { return StateFilter.IsSet() && StateFilter.GetValue() == State ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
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
				SNew(STextBlock).Text_Lambda([this, State, Label]
				{
					// Failed also counts the assets where only part of the text failed.
					const int32 Count = State == EAssetRowState::Failed
						? CountState(EAssetRowState::Failed) + CountState(EAssetRowState::Partial)
						: CountState(State);
					return FText::Format(INVTEXT("{0} {1}"), Label, Count);
				})
			]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeFilterBar()
{
	return SNew(SHorizontalBox)
		.Visibility_Lambda([this] { return Rows.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(8.f, 8.f)
		[
			SNew(SSearchBox)
			.HintText(PickText(TEXT("搜索名字、类型或文件夹 | Search name, type or folder")))
			.OnTextChanged_Lambda([this](const FText& Text) { SearchText = Text.ToString(); RebuildVisibleRows(); })
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeEmptyState()
{
	return SNew(SVerticalBox)
		.Visibility_Lambda([this] { return VisibleRows.Num() == 0 ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Justification(ETextJustify::Center)
			.Text_Lambda([this]
			{
				if (Rows.Num() > 0)
				{
					return PickText(TEXT("没有符合筛选条件的资产。 | No asset matches the current filter."));
				}
				return PickText(TEXT("把要翻译的资产加进来。\n支持 String Table、Data Table、Widget 蓝图和蓝图；译文写在原文旁边，随时可以还原。 | Add the assets to translate.\nString Tables, Data Tables, Widget Blueprints and Blueprints. The translation goes next to the original and can be restored any time."));
			})
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 14.f, 0.f, 0.f)
		[
			SNew(SButton)
			.Visibility_Lambda([this] { return Rows.Num() == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
			.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
			.Text(PickText(TEXT("添加内容浏览器里选中的资产 | Add Content Browser Selection")))
			.OnClicked_Lambda([this] { AddContentBrowserSelection(); return FReply::Handled(); })
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 10.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Visibility_Lambda([this] { return Rows.Num() == 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(PickText(TEXT("也可以把资产拖到这里，或在内容浏览器里右键资产 →“资产翻译”。 | You can also drag assets here, or right-click assets in the Content Browser > Asset Translation.")))
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeBanner()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(10.f, 6.f))
		.Visibility_Lambda([this] { return bUnsavedChanges && !IsWorking() ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.ColorAndOpacity(ColorGood)
					.Text(PickText(TEXT("资产已修改，还没有保存。 | The assets are changed but not saved yet.")))
				]
				// The reason of the last failure, so nobody has to dig through the log.
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.ColorAndOpacity(ColorWarning)
					.Visibility_Lambda([this] { return SumTallies().LastError.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
					.Text_Lambda([this]
					{
						return FText::Format(PickText(TEXT("失败原因：{0} | Why it failed: {0}")), FText::FromString(LanguageOneText::Pick(SumTallies().LastError)));
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f)
			[
				SNew(SButton)
				.Text(PickText(TEXT("保存这些资产 | Save These Assets")))
				.ToolTipText(PickText(TEXT("保存列表里被修改的资产，需要时会先签出。 | Save the changed assets in the list, checking them out first when needed.")))
				.OnClicked_Lambda([this] { SaveModifiedAssets(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.Text(PickText(TEXT("知道了 | Dismiss")))
				.OnClicked_Lambda([this] { bUnsavedChanges = false; return FReply::Handled(); })
			]
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeFooter()
{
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
			.IsEnabled_Lambda([this] { return NumSupported() > 0 && !IsWorking(); })
			.OnGetMenuContent(this, &SAssetTranslationPanel::MakeMoreMenu)
			.ButtonContent()
			[
				SNew(STextBlock).Text(PickText(TEXT("更多 | More")))
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 8.f, 0.f, 8.f)
		[
			SNew(SButton)
			.Text(PickText(TEXT("还原 | Restore")))
			.ToolTipText(PickText(TEXT("去掉译文，恢复成原文。 | Remove the translation and bring back the original text.")))
			.IsEnabled_Lambda([this] { return NumSupported() > 0 && !IsWorking(); })
			.OnClicked_Lambda([this] { Run(EAssetTranslationOp::Restore); return FReply::Handled(); })
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 8.f, 8.f, 8.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
			.Text_Lambda([this] { return FText::Format(PickText(TEXT("翻译 {0} 个资产 | Translate {0} Assets")), NumSupported()); })
			.ToolTipText(PickText(TEXT("把每条文本翻译后写在原文旁边。已翻译的文本会按原文重新翻译，不会叠加。 | Write the translation next to every text. Text that is already translated is translated again from its original, never stacked.")))
			.IsEnabled_Lambda([this] { return NumSupported() > 0 && !IsWorking(); })
			.OnClicked_Lambda([this]
			{
				if (!GetDefault<ULanguageOneSettings>()->bConfirmBeforeAssetTranslation || FAssetTranslatorUI::ConfirmTranslate(NumSupported()))
				{
					Run(EAssetTranslationOp::Translate);
				}
				return FReply::Handled();
			})
		];
}

TSharedRef<SWidget> SAssetTranslationPanel::MakeMoreMenu()
{
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(
		PickText(TEXT("清除原文… | Clear Original…")),
		PickText(TEXT("只保留译文，原文删除后不能再还原。目前支持 String Table 和 Data Table。 | Keep only the translation. The original cannot be restored afterwards. String Tables and Data Tables only for now.")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::ConfirmAndClearOriginal)));
	return Menu.MakeWidget();
}

TSharedRef<ITableRow> SAssetTranslationPanel::MakeRow(FRowPtr Row, const TSharedRef<STableViewBase>& Owner)
{
	const FString ClassName = LanguageOneAssetDataHelper::GetAssetClassName(Row->Asset);
	const UClass* AssetClass = Row->Asset.GetClass();
	const FSlateBrush* ClassIcon = AssetClass ? FSlateIconFinder::FindIconForClass(AssetClass).GetIcon() : nullptr;
	const float RowOpacity = Row->bSupported ? 1.f : 0.45f;

	return SNew(STableRow<FRowPtr>, Owner)
		.Padding(FMargin(0.f, 3.f))
		[
			SNew(SHorizontalBox)
			// Status: a spinner while requests are out, a coloured dot otherwise.
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 8.f, 0.f)
			[
				SNew(SBox).WidthOverride(14.f).HAlign(HAlign_Center)
				[
					SNew(SWidgetSwitcher)
					.WidgetIndex_Lambda([Row] { return Row->GetState() == EAssetRowState::Working ? 1 : 0; })
					+ SWidgetSwitcher::Slot()
					[
						SNew(STextBlock)
						.Text(INVTEXT("●"))
						.ColorAndOpacity_Lambda([Row] { return FSlateColor(StateColor(Row->GetState())); })
					]
					+ SWidgetSwitcher::Slot()
					[
						SNew(SCircularThrobber).Radius(5.f)
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SImage)
				.Image(ClassIcon)
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
				.ColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, RowOpacity))
				.Visibility(ClassIcon ? EVisibility::Visible : EVisibility::Collapsed)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromName(Row->Asset.AssetName))
				.ColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, RowOpacity))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([Row] { return RowResultText(*Row); })
				.ToolTipText_Lambda([Row]
				{
					const bool bHasError = Row->Tally.IsValid() && !Row->Tally->LastError.IsEmpty();
					return bHasError ? FText::FromString(LanguageOneText::Pick(Row->Tally->LastError)) : RowResultText(*Row);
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
				.Text(FText::FromString(ClassName + TEXT(" · ") + Row->Asset.PackagePath.ToString()))
			]
		];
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
		FText::GetEmpty(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"),
		FUIAction(FExecuteAction::CreateSP(this, &SAssetTranslationPanel::RemoveSelected),
			FCanExecuteAction::CreateLambda([this] { return !IsWorking(); })));
	return Menu.MakeWidget();
}

// ---------------------------------------------------------------- state

void SAssetTranslationPanel::SetAssets(const TArray<FAssetData>& Assets)
{
	if (IsWorking())
	{
		AddAssets(Assets);
		return;
	}
	Rows.Reset();
	LastRunOp = EAssetTranslationOp::None;
	bUnsavedChanges = false;
	AddAssets(Assets);
}

void SAssetTranslationPanel::AddAssets(const TArray<FAssetData>& Assets)
{
	for (const FAssetData& Asset : Assets)
	{
		const bool bKnown = Rows.ContainsByPredicate([&Asset](const FRowPtr& Row) { return Row->Asset.PackageName == Asset.PackageName && Row->Asset.AssetName == Asset.AssetName; });
		if (!bKnown && Asset.IsValid())
		{
			const FRowPtr Row = MakeShared<FAssetTranslationRow>();
			Row->Asset = Asset;
			Row->bSupported = FAssetTranslator::CanTranslateAsset(Asset);
			Rows.Add(Row);
		}
	}
	// Translatable assets first, the rest greyed out at the bottom.
	Rows.StableSort([](const FRowPtr& A, const FRowPtr& B) { return A->bSupported && !B->bSupported; });
	RebuildVisibleRows();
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
	return Row.Asset.AssetName.ToString().Contains(SearchText)
		|| Row.Asset.PackagePath.ToString().Contains(SearchText)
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
	}
	return Sum;
}

TOptional<float> SAssetTranslationPanel::GetRunProgress() const
{
	const FTranslationTally Sum = SumTallies();
	if (LastRunOp != EAssetTranslationOp::Translate || Sum.Sent == 0)
	{
		return TOptional<float>();
	}
	return float(Sum.Succeeded + Sum.Failed) / float(Sum.Sent);
}

FText SAssetTranslationPanel::GetHeadline() const
{
	const FTranslationTally Sum = SumTallies();
	switch (LastRunOp)
	{
	case EAssetTranslationOp::None:
		return FText::Format(PickText(TEXT("{0} 个资产可以翻译 | {0} assets can be translated")), NumSupported());

	case EAssetTranslationOp::Translate:
		if (IsWorking())
		{
			return FText::Format(PickText(TEXT("正在翻译… {0} / {1} 条文本 | Translating… {0} / {1} texts")), Sum.Succeeded + Sum.Failed, Sum.Sent);
		}
		if (Sum.Sent == 0)
		{
			return PickText(TEXT("没有找到要翻译的文本 | No text to translate"));
		}
		return Sum.Failed == 0
			? FText::Format(PickText(TEXT("已翻译 {0} 条文本 | {0} texts translated")), Sum.Succeeded)
			: FText::Format(PickText(TEXT("已翻译 {0} 条，{1} 条失败 | {0} translated, {1} failed")), Sum.Succeeded, Sum.Failed);

	case EAssetTranslationOp::Restore:
		return IsWorking()
			? PickText(TEXT("正在还原… | Restoring…"))
			: FText::Format(PickText(TEXT("已还原 {0} 个资产 | {0} assets restored")), CountState(EAssetRowState::Done) + CountState(EAssetRowState::Partial));

	case EAssetTranslationOp::Clear:
		return FText::Format(PickText(TEXT("已清除 {0} 个资产的原文 | Original text cleared in {0} assets")), CountState(EAssetRowState::Done));
	}
	return FText::GetEmpty();
}

FText SAssetTranslationPanel::GetSubline() const
{
	const ULanguageOneSettings* Settings = GetDefault<ULanguageOneSettings>();
	const FText Language = EnumDisplayName(StaticEnum<ETranslateTargetLanguage>(), int64(Settings->TargetLanguage));
	const FText Provider = EnumDisplayName(StaticEnum<ETranslateProvider>(), int64(Settings->TranslateProvider));
	if (IsFreeService(Settings->TranslateProvider) && Settings->bEnableAutoFallback)
	{
		return FText::Format(PickText(TEXT("翻译成 {0} · {1} · 失败时自动换线 | To {0} · {1} · falls back when it fails")), Language, Provider);
	}
	return FText::Format(PickText(TEXT("翻译成 {0} · {1} | To {0} · {1}")), Language, Provider);
}

FText SAssetTranslationPanel::GetFooterText() const
{
	if (Rows.Num() == 0)
	{
		return FText::GetEmpty();
	}
	if (IsWorking())
	{
		return PickText(TEXT("翻译结果陆续返回中，可以继续干别的。 | Results are coming in; you can keep working meanwhile."));
	}
	return PickText(TEXT("双击打开资产，右键查看更多操作。 | Double-click to open an asset, right-click for more."));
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
}

void SAssetTranslationPanel::ClearList()
{
	Rows.Reset();
	LastRunOp = EAssetTranslationOp::None;
	bUnsavedChanges = false;
	RebuildVisibleRows();
}

void SAssetTranslationPanel::RemoveSelected()
{
	const TArray<FRowPtr> Selected = ListView->GetSelectedItems();
	Rows.RemoveAll([&Selected](const FRowPtr& Row) { return Selected.Contains(Row); });
	RebuildVisibleRows();
}

void SAssetTranslationPanel::Run(EAssetTranslationOp Op)
{
	if (IsWorking())
	{
		return;
	}
	LastRunOp = Op;
	for (const FRowPtr& Row : Rows)
	{
		if (!Row->bSupported)
		{
			continue;
		}
		Row->LastOp = Op;
		Row->bLoadFailed = false;
		Row->bClearSkipped = false;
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
			bool bTypeHandled = false;
			bLoaded = FAssetTranslator::ClearOriginalAsset(Row->Asset, bTypeHandled);
			Row->bClearSkipped = !bTypeHandled;
		}
		Row->bLoadFailed = !bLoaded;
	}
	bUnsavedChanges = true;
	StateFilter.Reset();
	RebuildVisibleRows();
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
	TArray<UPackage*> Packages;
	for (const FRowPtr& Row : Rows)
	{
		UPackage* Package = FindPackage(nullptr, *Row->Asset.PackageName.ToString());
		if (Package && Package->IsDirty())
		{
			Packages.Add(Package);
		}
	}
	if (Packages.Num() > 0)
	{
		FEditorFileUtils::PromptForCheckoutAndSave(Packages, true, false);
	}
	bUnsavedChanges = false;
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

FReply SAssetTranslationPanel::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	return DragDropEvent.GetOperationAs<FAssetDragDropOp>().IsValid() ? FReply::Handled() : FReply::Unhandled();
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
