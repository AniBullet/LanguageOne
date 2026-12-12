// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetTranslatorUI.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "LanguageOneStyle.h"
#include "LanguageOneText.h"
#include "SAssetTranslationPanel.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

using LanguageOneText::PickText;

namespace
{
	const FName AssetTranslationTabId(TEXT("LanguageOneAssetTranslation"));

	TWeakPtr<SAssetTranslationPanel>& OpenPanel()
	{
		static TWeakPtr<SAssetTranslationPanel> Panel;
		return Panel;
	}

	TSharedRef<SDockTab> SpawnAssetTranslationTab(const FSpawnTabArgs&)
	{
		TSharedRef<SAssetTranslationPanel> Panel = SNew(SAssetTranslationPanel);
		OpenPanel() = Panel;
		return SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			.Label(LanguageOneText::LiveText(TEXT("资产翻译 | Asset Translation")))
			[
				Panel
			];
	}

	void AddNotification(const FString& Message, float Seconds, SNotificationItem::ECompletionState State, const FSlateBrush* Image)
	{
		FNotificationInfo Info(PickText(Message));
		Info.ExpireDuration = Seconds;
		if (Image)
		{
			Info.Image = Image;
		}
		const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info);
		if (Item.IsValid() && State != SNotificationItem::CS_None)
		{
			Item->SetCompletionState(State);
		}
	}
}

namespace
{
	FDelegateHandle CultureChangedHandle;
	// Owned by the global tab manager; valid from RegisterTab until UnregisterTab.
	FTabSpawnerEntry* RegisteredSpawner = nullptr;

	// The Tools menu entry takes a fixed name, so set it again after a language switch.
	void SetSpawnerTexts(FTabSpawnerEntry& Spawner)
	{
		Spawner
			.SetDisplayName(PickText(TEXT("资产翻译 | Asset Translation")))
			.SetTooltipText(PickText(TEXT("批量翻译 String Table、Data Table、Widget 蓝图和蓝图里的文本 | Translate the text in String Tables, Data Tables, Widget Blueprints and Blueprints")));
	}
}

void FAssetTranslatorUI::RegisterTab()
{
	FTabSpawnerEntry& Spawner = FGlobalTabmanager::Get()->RegisterNomadTabSpawner(AssetTranslationTabId, FOnSpawnTab::CreateStatic(&SpawnAssetTranslationTab));
	SetSpawnerTexts(Spawner);
	RegisteredSpawner = &Spawner;
	CultureChangedHandle = FInternationalization::Get().OnCultureChanged().AddLambda([]()
	{
		if (RegisteredSpawner)
		{
			SetSpawnerTexts(*RegisteredSpawner);
		}
	});
	Spawner.SetIcon(FSlateIcon(FLanguageOneStyle::GetStyleSetName(), "LanguageOne.TranslateCommentAction"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory());
}

void FAssetTranslatorUI::UnregisterTab()
{
	FInternationalization::Get().OnCultureChanged().Remove(CultureChangedHandle);
	RegisteredSpawner = nullptr;
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(AssetTranslationTabId);
	}
}

void FAssetTranslatorUI::OpenAssetTranslation(const TArray<FAssetData>& Assets)
{
	FGlobalTabmanager::Get()->TryInvokeTab(AssetTranslationTabId);
	if (const TSharedPtr<SAssetTranslationPanel> Panel = OpenPanel().Pin())
	{
		Panel->SetAssets(Assets);
	}
}

namespace
{
	/** A small modal question. Cancel has the focus, so Enter or Space never confirms by accident. */
	bool AskToConfirm(const FText& Title, const FText& Question, const FText& Detail, const FText& ConfirmLabel, bool bDestructive)
	{
	bool bConfirmed = false;
	TSharedPtr<SButton> CancelButton;

	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(Title)
		.SizingRule(ESizingRule::Autosized)
		.AutoCenter(EAutoCenter::PreferredWorkArea)
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	const TWeakPtr<SWindow> WeakWindow = Window;
	auto Close = [WeakWindow]
	{
		if (const TSharedPtr<SWindow> Pinned = WeakWindow.Pin())
		{
			Pinned->RequestDestroyWindow();
		}
	};

	Window->SetContent(
		SNew(SBox)
		.WidthOverride(420.f)
		.Padding(FMargin(16.f, 16.f, 16.f, 12.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
				.Text(Question)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(Detail)
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.f, 16.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
				[
					SAssignNew(CancelButton, SButton)
					.Text(PickText(TEXT("取消 | Cancel")))
					.OnClicked_Lambda([Close] { Close(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.ForegroundColor(bDestructive ? FSlateColor(FStyleColors::Error) : FSlateColor::UseForeground())
					.Text(ConfirmLabel)
					.OnClicked_Lambda([Close, &bConfirmed] { bConfirmed = true; Close(); return FReply::Handled(); })
				]
			]
		]);

	Window->SetWidgetToFocusOnActivate(CancelButton);
	FSlateApplication::Get().AddModalWindow(Window, FGlobalTabmanager::Get()->GetRootWindow());
	return bConfirmed;
	}
}

bool FAssetTranslatorUI::ConfirmClearOriginal(int32 AssetCount)
{
	return AskToConfirm(
		PickText(TEXT("清除原文 | Clear Original")),
		FText::Format(PickText(TEXT("从 {0} 个资产中删除原文？ | Delete the original text from {0} assets?")), AssetCount),
		PickText(TEXT("只保留译文。之后“还原”找不回原文，建议先提交版本控制。 | Only the translation stays. Restore cannot bring the original back, so commit to source control first.")),
		PickText(TEXT("清除原文 | Clear Original")),
		true);
}

bool FAssetTranslatorUI::ConfirmTranslate(int32 AssetCount)
{
	return AskToConfirm(
		PickText(TEXT("确认翻译 | Confirm Translation")),
		FText::Format(PickText(TEXT("翻译 {0} 个资产？ | Translate {0} assets?")), AssetCount),
		PickText(TEXT("翻译会直接修改资产，已有的译文会从原文重新翻译。可以随时“还原”。 | Translation changes the assets directly; existing translations are translated again from the original. You can Restore at any time.")),
		PickText(TEXT("翻译 | Translate")),
		false);
}

void FAssetTranslatorUI::ShowInfoNotification(const FString& Message)
{
	AddNotification(Message, 3.f, SNotificationItem::CS_None, nullptr);
}

void FAssetTranslatorUI::ShowWarningNotification(const FString& Message)
{
	AddNotification(Message, 5.f, SNotificationItem::CS_None, FAppStyle::GetBrush("Icons.WarningWithColor"));
}

void FAssetTranslatorUI::ShowErrorNotification(const FString& Message)
{
	AddNotification(Message, 6.f, SNotificationItem::CS_Fail, nullptr);
}
