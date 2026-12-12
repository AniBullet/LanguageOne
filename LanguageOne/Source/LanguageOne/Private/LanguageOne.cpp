// Copyright Epic Games, Inc. All Rights Reserved.

#include "LanguageOne.h"
#include "LanguageOneStyle.h"
#include "LanguageOneCommands.h"
#include "LanguageOneSettings.h"
#include "LanguageOneCompatibility.h"
#include "LanguageOneText.h"
#include "CommentTranslator.h"
#include "AssetTranslator.h"
#include "AssetTranslatorUI.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Misc/MessageDialog.h"
#include "ToolMenus.h"
#include "LevelEditor.h"
#include "Framework/Commands/Commands.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Engine/Blueprint.h"
#include "EdGraphNode_Comment.h"
#include "SGraphPanel.h"
#include "GraphEditor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Input/Events.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Misc/CoreDelegates.h"

#define LOCTEXT_NAMESPACE "FLanguageOneModule"

// 前向声明
FString GetLanguageCode(EEditorLanguage Language);

// 全局快捷键处理器
class FLanguageOneInputProcessor : public IInputProcessor
{
public:
	FLanguageOneInputProcessor(FLanguageOneModule* InModule)
		: Module(InModule)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
	{
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		// Alt + Q - 切换语言
		if (InKeyEvent.GetKey() == EKeys::Q && InKeyEvent.IsAltDown() && !InKeyEvent.IsControlDown() && !InKeyEvent.IsShiftDown())
		{
			if (Module)
			{
				Module->SwitchLanguage();
			}
			return true;
		}

		// Alt + E - 翻译蓝图节点注释
		if (InKeyEvent.GetKey() == EKeys::E && InKeyEvent.IsAltDown() && !InKeyEvent.IsControlDown() && !InKeyEvent.IsShiftDown())
		{
			if (Module)
			{
				Module->TranslateComment();
			}
			return true;
		}

		return false;
	}

private:
	FLanguageOneModule* Module;
};

void FLanguageOneModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
	
	FLanguageOneStyle::Initialize();
	FLanguageOneStyle::ReloadTextures();

	FLanguageOneCommands::Register();

	UE_LOG(LogTemp, Log, TEXT("LanguageOne module starting up"));
	UE_LOG(LogTemp, Log, TEXT("LanguageOne commands registered"));

	PluginCommands = MakeShareable(new FUICommandList);
	
	// 注册语言切换命令
	PluginCommands->MapAction(
		FLanguageOneCommands::Get().PluginAction,
		FExecuteAction::CreateRaw(this, &FLanguageOneModule::SwitchLanguage),
		FCanExecuteAction());
	UE_LOG(LogTemp, Log, TEXT("Mapped PluginAction (Switch Language): Alt+Q"));
	
	// 注册翻译蓝图注释命令
	PluginCommands->MapAction(
		FLanguageOneCommands::Get().TranslateCommentAction,
		FExecuteAction::CreateRaw(this, &FLanguageOneModule::TranslateComment),
		FCanExecuteAction());
	UE_LOG(LogTemp, Log, TEXT("Mapped TranslateCommentAction (Translate Comment): Alt+E"));

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FLanguageOneModule::RegisterMenus));
	
	// 注册 Content Browser 扩展
	RegisterContentBrowserExtensions();

	// 免费翻译服务自动切换时提示用户
	FreeServiceSwitchedHandle = FCommentTranslator::OnFreeServiceSwitched().AddLambda([](const FString& ServiceName)
	{
		FAssetTranslatorUI::ShowInfoNotification(FString::Printf(TEXT("已自动切换到 %s | Switched to %s"), *ServiceName, *ServiceName));
	});

	FAssetTranslatorUI::RegisterTab();

	// 注册全局快捷键处理器（在所有编辑器中都能工作）
	if (FSlateApplication::IsInitialized())
	{
		InputProcessor = MakeShareable(new FLanguageOneInputProcessor(this));
		FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor, 0);
		UE_LOG(LogTemp, Log, TEXT("LanguageOne global input processor registered (Alt+Q, Alt+E)"));
	}

	// 同时也注册到 LevelEditor 的命令列表（用于菜单）
	if (FModuleManager::Get().IsModuleLoaded("LevelEditor"))
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		LevelEditorModule.GetGlobalLevelEditorActions()->Append(PluginCommands.ToSharedRef());
		UE_LOG(LogTemp, Log, TEXT("LanguageOne commands registered to LevelEditor for menus"));
	}

	// 设置页按编辑器语言显示，切换语言后重新挑一遍
	RegisterSettingsSection();
	CultureChangedHandle = FInternationalization::Get().OnCultureChanged().AddRaw(this, &FLanguageOneModule::RegisterSettingsSection);

	MoveSettingsOutOfProjectConfig();

	// 初始化当前语言显示
	ULanguageOneSettings* Settings = GetMutableDefault<ULanguageOneSettings>();
	if (Settings)
	{
		FString CurrentCulture = FInternationalization::Get().GetCurrentCulture()->GetName();
		Settings->CurrentEditorLanguage = CurrentCulture;
		
		UE_LOG(LogTemp, Log, TEXT("Current=%s, LanguageA=%s, LanguageB=%s"), 
			*CurrentCulture, *GetLanguageCode(Settings->SourceEditorLanguage), *GetLanguageCode(Settings->TargetEditorLanguage));
	}
}

void FLanguageOneModule::MoveSettingsOutOfProjectConfig()
{
	const ULanguageOneSettings* Settings = GetDefault<ULanguageOneSettings>();
	const bool bHasKeys = !Settings->BaiduAppId.IsEmpty() || !Settings->BaiduSecretKey.IsEmpty()
		|| !Settings->GoogleApiKey.IsEmpty() || !Settings->CustomApiKey.IsEmpty();

	FString ProjectIniPath;
	FString Error;
	FString Message;
	bool bWarning = false;
	if (ULanguageOneSettings::MoveSettingsOutOfProjectConfig(ProjectIniPath, Error))
	{
		UE_LOG(LogTemp, Warning, TEXT("LanguageOne: moved settings out of %s into the per-user Saved config"), *ProjectIniPath);
		Message = LanguageOneText::Pick(TEXT("LanguageOne 的设置以前存在项目的 Config/DefaultEditorPerProjectUserSettings.ini 里，现已移到你自己的本地配置，并从该文件删除。如果它在版本控制里，请提交这次改动。 | LanguageOne settings used to be saved in the project's Config/DefaultEditorPerProjectUserSettings.ini. They are now in your own local config and removed from that file. If the file is under source control, submit the change."));
		if (bHasKeys)
		{
			Message += (LanguageOneText::IsChineseEditor() ? TEXT("") : TEXT(" ")) + LanguageOneText::Pick(TEXT("里面有 API 密钥；如果之前提交过，建议到服务商那里重置。 | It held API keys; if it was ever committed, reset them with the provider."));
		}
	}
	else if (!Error.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("LanguageOne: settings found in %s but not moved (%s)"), *ProjectIniPath, *Error);
		Message = LanguageOneText::Pick(TEXT("项目的 Config/DefaultEditorPerProjectUserSettings.ini 里存有 LanguageOne 的设置（可能含 API 密钥），但文件只读或无法写入，没能移走。签出该文件后重启编辑器，或手动删掉 [/Script/LanguageOne.LanguageOneSettings] 这一段。 | The project's Config/DefaultEditorPerProjectUserSettings.ini holds LanguageOne settings (possibly API keys), but the file is read-only or could not be written. Check it out and restart the editor, or delete the [/Script/LanguageOne.LanguageOneSettings] section by hand."));
		bWarning = true;
	}
	if (Message.IsEmpty())
	{
		return;
	}

	// 启动时通知会被闪屏挡住，等引擎初始化完再显示，并停留到用户自己关掉。
	auto Show = [Message, bWarning]()
	{
		FNotificationInfo Info(FText::FromString(Message));
		Info.bFireAndForget = false;
		Info.bUseSuccessFailIcons = false;
		Info.Image = FAppStyle::GetBrush(bWarning ? "Icons.WarningWithColor" : "Icons.InfoWithColor");
		Info.WidthOverride = 480.f;
		TSharedRef<TWeakPtr<SNotificationItem>> WeakItem = MakeShared<TWeakPtr<SNotificationItem>>();
		Info.ButtonDetails.Add(FNotificationButtonInfo(
			LanguageOneText::PickText(TEXT("知道了 | Got it")),
			FText::GetEmpty(),
			FSimpleDelegate::CreateLambda([WeakItem]()
			{
				if (TSharedPtr<SNotificationItem> Pinned = WeakItem->Pin())
				{
					Pinned->ExpireAndFadeout();
				}
			}),
			SNotificationItem::CS_None));
		*WeakItem = FSlateNotificationManager::Get().AddNotification(Info);
	};
	FCoreDelegates::OnPostEngineInit.AddLambda(Show);
}

void FLanguageOneModule::RegisterSettingsSection()
{
	ULanguageOneSettings::ApplyEditorLanguage();
	GetMutableDefault<ULanguageOneSettings>()->CurrentEditorLanguage = FInternationalization::Get().GetCurrentCulture()->GetName();
	// The engine keeps an existing section for the same object, so its description only changes after unregistering.
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Editor", "Plugins", "LanguageOne");
		SettingsModule->RegisterSettings("Editor", "Plugins", "LanguageOne",
			LOCTEXT("LanguageOneSettingsName", "LanguageOne"),
			LanguageOneText::PickText(TEXT("切换编辑器语言、翻译服务和译文显示方式 | Editor language switching, translation service and how translations are shown")),
			GetMutableDefault<ULanguageOneSettings>()
		);
	}
}

void FLanguageOneModule::ShutdownModule()
{
	FInternationalization::Get().OnCultureChanged().Remove(CultureChangedHandle);

	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.

	// 注销全局快捷键处理器
	if (FSlateApplication::IsInitialized() && InputProcessor.IsValid())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
		UE_LOG(LogTemp, Log, TEXT("LanguageOne global input processor unregistered"));
	}

	// Unregister settings
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Editor", "Plugins", "LanguageOne");
	}

	FCommentTranslator::OnFreeServiceSwitched().Remove(FreeServiceSwitchedHandle);

	UToolMenus::UnRegisterStartupCallback(this);

	UToolMenus::UnregisterOwner(this);

	FLanguageOneStyle::Shutdown();

	FLanguageOneCommands::Unregister();

	FAssetTranslatorUI::UnregisterTab();
}

void FLanguageOneModule::RegisterMenus()
{
	UE_LOG(LogTemp, Log, TEXT("LanguageOne registering menus"));

	// Owner will be used for cleanup in call to UToolMenus::UnregisterOwner
	FToolMenuOwnerScoped OwnerScoped(this);

	{
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window");
		{
			FToolMenuSection& Section = Menu->FindOrAddSection("WindowLayout");
			Section.AddMenuEntryWithCommandList(FLanguageOneCommands::Get().PluginAction, PluginCommands);
			UE_LOG(LogTemp, Log, TEXT("Added PluginAction to Window menu"));
		}
	}

	// 主编辑器工具栏 - 版本兼容
	{
#if ENGINE_MAJOR_VERSION >= 5
		// UE5+ 使用细分的工具栏
		UToolMenu* ToolbarMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar.PlayToolBar");
#else
		// UE 4.26-4.27 使用统一的工具栏
		UToolMenu* ToolbarMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar");
#endif
		{
			FToolMenuSection& Section = ToolbarMenu->FindOrAddSection("LanguageOneTools");
			{
				FToolMenuEntry& Entry = Section.AddEntry(FToolMenuEntry::InitToolBarButton(FLanguageOneCommands::Get().PluginAction));
				Entry.SetCommandList(PluginCommands);
				UE_LOG(LogTemp, Log, TEXT("Added PluginAction button to LevelEditor toolbar"));
			}
		}
	}

	// 资源编辑器工具栏
	{
		// UE 5.1+ 显式指定图标
		UToolMenu* ToolbarMenu = UToolMenus::Get()->ExtendMenu("AssetEditorToolbar.CommonActions");
		{
			FToolMenuSection& Section = ToolbarMenu->FindOrAddSection("LanguageOneTools");
			{
				FToolMenuEntry LanguageEntry = FToolMenuEntry::InitToolBarButton(
					FLanguageOneCommands::Get().PluginAction,
					LOCTEXT("SwitchLanguage", "Switch Language"),
					LOCTEXT("SwitchLanguageTooltip", "Switch editor language (Alt+Q)"),
					FSlateIcon(FLanguageOneStyle::GetStyleSetName(), "LanguageOne.PluginAction")
				);
				LanguageEntry.SetCommandList(PluginCommands);
				Section.AddEntry(LanguageEntry);
				UE_LOG(LogTemp, Log, TEXT("Added PluginAction button to AssetEditor toolbar"));
			}
			{
				FToolMenuEntry TranslateEntry = FToolMenuEntry::InitToolBarButton(
					FLanguageOneCommands::Get().TranslateCommentAction,
					LOCTEXT("TranslateComment", "Translate Comment"),
					LOCTEXT("TranslateCommentTooltip", "Translate blueprint node comments (Alt+E)"),
					FSlateIcon(FLanguageOneStyle::GetStyleSetName(), "LanguageOne.TranslateCommentAction")
				);
				TranslateEntry.SetCommandList(PluginCommands);
				Section.AddEntry(TranslateEntry);
				UE_LOG(LogTemp, Log, TEXT("Added TranslateCommentAction button to AssetEditor toolbar"));
			}
		}
	}
	
	UE_LOG(LogTemp, Log, TEXT("LanguageOne menus registered successfully"));
}

void FLanguageOneModule::RegisterContentBrowserExtensions()
{
	UE_LOG(LogTemp, Log, TEXT("LanguageOne registering Content Browser extensions"));

	// 注册 Content Browser 资产菜单扩展
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	
	TArray<FContentBrowserMenuExtender_SelectedAssets>& MenuExtenders = ContentBrowserModule.GetAllAssetViewContextMenuExtenders();
	
	MenuExtenders.Add(FContentBrowserMenuExtender_SelectedAssets::CreateLambda(
		[this](const TArray<FAssetData>& SelectedAssets)
		{
			TSharedRef<FExtender> Extender = MakeShareable(new FExtender());
			
			// 检查是否有可翻译的资产
			bool bHasTranslatableAssets = false;
			for (const FAssetData& AssetData : SelectedAssets)
			{
				if (FAssetTranslator::CanTranslateAsset(AssetData))
				{
					bHasTranslatableAssets = true;
					break;
				}
			}
			
			if (bHasTranslatableAssets)
			{
				Extender->AddMenuExtension(
					"CommonAssetActions",
					EExtensionHook::After,
					nullptr,
					FMenuExtensionDelegate::CreateLambda([this, SelectedAssets](FMenuBuilder& MenuBuilder)
					{
						this->OnExtendContentBrowserAssetSelectionMenu(MenuBuilder, SelectedAssets);
					})
				);
			}
			
			return Extender;
		}
	));
	
	UE_LOG(LogTemp, Log, TEXT("LanguageOne Content Browser extensions registered"));
}

void FLanguageOneModule::OnExtendContentBrowserAssetSelectionMenu(FMenuBuilder& MenuBuilder, TArray<FAssetData> SelectedAssets)
{
	MenuBuilder.BeginSection("LanguageOneAssetActions", LanguageOneText::PickText(TEXT("LanguageOne 翻译 | LanguageOne Translation")));
	{
		// 添加资产翻译菜单项
		MenuBuilder.AddMenuEntry(
			LanguageOneText::PickText(TEXT("资产翻译 | Asset Translation")),
			LanguageOneText::PickText(TEXT("在资产翻译面板里打开选中的资产 | Open the selected assets in the Asset Translation panel\n支持： | Supported:\nString Table, Data Table, Widget Blueprint, Blueprint")),
			FSlateIcon(FLanguageOneStyle::GetStyleSetName(), "LanguageOne.TranslateCommentAction"),
			FUIAction(
				FExecuteAction::CreateLambda([SelectedAssets]()
				{
					FAssetTranslatorUI::OpenAssetTranslation(SelectedAssets);
				}),
				FCanExecuteAction::CreateLambda([SelectedAssets]()
				{
					// 检查是否有可翻译的资产
					for (const FAssetData& AssetData : SelectedAssets)
					{
						if (FAssetTranslator::CanTranslateAsset(AssetData))
						{
							return true;
						}
					}
					return false;
				})
			)
		);
	}
	MenuBuilder.EndSection();
}

void FLanguageOneModule::TranslateCurrentAsset()
{
	UE_LOG(LogTemp, Log, TEXT("TranslateCurrentAsset called"));
	
	// 获取当前编辑的资产
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!AssetEditorSubsystem)
	{
		UE_LOG(LogTemp, Warning, TEXT("Failed to get AssetEditorSubsystem"));
		return;
	}
	
	TArray<UObject*> EditedAssets = AssetEditorSubsystem->GetAllEditedAssets();
	if (EditedAssets.Num() == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("No assets currently being edited"));
		
		FAssetTranslatorUI::ShowInfoNotification(TEXT("没有打开的资产 | No assets are currently open"));
		return;
	}
	
	// 转换为 FAssetData 数组
	TArray<FAssetData> AssetsToTranslate;
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
	
	for (UObject* Asset : EditedAssets)
	{
		if (Asset)
		{
			FAssetData AssetData = LanguageOneAssetDataHelper::GetAssetByObjectPath(AssetRegistry, FSoftObjectPath(Asset));
			if (AssetData.IsValid())
			{
				AssetsToTranslate.Add(AssetData);
			}
		}
	}
	
	if (AssetsToTranslate.Num() > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("Found %d assets to translate"), AssetsToTranslate.Num());
		FAssetTranslator::TranslateSelectedAssets(AssetsToTranslate);
	}
}

FString GetLanguageCode(EEditorLanguage Language)
{
	switch (Language)
	{
	case EEditorLanguage::English: return TEXT("en");
	case EEditorLanguage::ChineseSimplified: return TEXT("zh-CN");
	case EEditorLanguage::ChineseTraditional: return TEXT("zh-TW");
	case EEditorLanguage::Japanese: return TEXT("ja");
	case EEditorLanguage::Korean: return TEXT("ko");
	case EEditorLanguage::German: return TEXT("de");
	case EEditorLanguage::French: return TEXT("fr");
	case EEditorLanguage::Spanish: return TEXT("es");
	case EEditorLanguage::Russian: return TEXT("ru");
	case EEditorLanguage::Portuguese: return TEXT("pt");
	case EEditorLanguage::Italian: return TEXT("it");
	default: return TEXT("en");
	}
}

void FLanguageOneModule::SwitchLanguage()
{
	UE_LOG(LogTemp, Log, TEXT("SwitchLanguage called"));

	ULanguageOneSettings* Settings = GetMutableDefault<ULanguageOneSettings>();
	if (!Settings)
	{
		return;
	}

	FString CurrentCulture = FInternationalization::Get().GetCurrentCulture()->GetName();
	FString LanguageACode = GetLanguageCode(Settings->SourceEditorLanguage);
	FString LanguageBCode = GetLanguageCode(Settings->TargetEditorLanguage);
	FString NewCulture;

	// 检查 A 和 B 是否相同
	if (LanguageACode == LanguageBCode)
	{
		FAssetTranslatorUI::ShowWarningNotification(TEXT("语言 A 和语言 B 相同，请在设置里改掉一个 | Language A and B are the same. Change one of them in the settings"));
		return;
	}

	// 简单的 A/B 切换逻辑
	// 1. 如果当前是 A (或 A 的变体)，切换到 B
	// 2. 如果当前是 B (或 B 的变体)，切换到 A
	// 3. 既不是 A 也不是 B，切换到 A（默认行为）

	bool bIsA = CurrentCulture.StartsWith(LanguageACode);
	bool bIsB = CurrentCulture.StartsWith(LanguageBCode);

	if (bIsA)
	{
		// 当前是 A -> 切换到 B
		NewCulture = LanguageBCode;
		UE_LOG(LogTemp, Log, TEXT("Switching from Language A (%s) to Language B (%s)"), *CurrentCulture, *NewCulture);
	}
	else if (bIsB)
	{
		// 当前是 B -> 切换到 A
		NewCulture = LanguageACode;
		UE_LOG(LogTemp, Log, TEXT("Switching from Language B (%s) to Language A (%s)"), *CurrentCulture, *NewCulture);
	}
	else
	{
		// 既不是 A 也不是 B -> 切换到 A
		NewCulture = LanguageACode;
		UE_LOG(LogTemp, Log, TEXT("Current (%s) matches neither A nor B. Switching to Language A (%s)"), *CurrentCulture, *NewCulture);
	}

	// 切换语言
	FInternationalization::Get().SetCurrentCulture(NewCulture);

	// 更新当前语言显示
	Settings->CurrentEditorLanguage = NewCulture;
	Settings->SaveConfig();

	// Refresh the UI
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().InvalidateAllWidgets(true);
	}

	UE_LOG(LogTemp, Log, TEXT("Language switched to: %s"), *NewCulture);
}

void FLanguageOneModule::TranslateComment()
{
	UE_LOG(LogTemp, Log, TEXT("TranslateComment called"));
	
	// 优先尝试翻译当前活动的资产编辑器（如 StringTable, DataTable）
	if (TranslateActiveAssetEditor())
	{
		return;
	}

	// 专注于蓝图节点注释的翻译/还原
	// 资产翻译通过 Content Browser 右键菜单进行
	TranslateSelectedNodes();
}

bool FLanguageOneModule::TranslateActiveAssetEditor()
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> FocusedWidget = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!FocusedWidget.IsValid())
	{
		return false;
	}

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!AssetEditorSubsystem)
	{
		return false;
	}

	TArray<UObject*> EditedAssets = AssetEditorSubsystem->GetAllEditedAssets();
	TSet<FAssetEditorToolkit*> CheckedToolkits;

	for (UObject* Asset : EditedAssets)
	{
		IAssetEditorInstance* EditorInstance = AssetEditorSubsystem->FindEditorForAsset(Asset, false);
		if (!EditorInstance)
		{
			continue;
		}

		// 排除蓝图类型资产 - 蓝图应该走 TranslateSelectedNodes 流程以支持选中节点翻译
		// Blueprint 包括普通蓝图、Widget 蓝图、动画蓝图等
		if (Cast<UBlueprint>(Asset))
		{
			UE_LOG(LogTemp, Log, TEXT("Skipping Blueprint asset for TranslateActiveAssetEditor: %s (use TranslateSelectedNodes instead)"), *Asset->GetName());
			continue;
		}

		// Check if this editor owns the focused widget
		// Most editors inherit from FAssetEditorToolkit
		FAssetEditorToolkit* Toolkit = static_cast<FAssetEditorToolkit*>(EditorInstance);
		if (CheckedToolkits.Contains(Toolkit))
		{
			continue;
		}
		CheckedToolkits.Add(Toolkit);

		TSharedPtr<FTabManager> TabManager = Toolkit->GetTabManager();
		if (TabManager.IsValid())
		{
			// 检查焦点 Widget 是否在该编辑器的 Widget 树中
			TSharedPtr<SDockTab> OwnerTab = TabManager->GetOwnerTab();
            
			bool bIsDescendant = false;
			if (OwnerTab.IsValid())
			{
				TSharedPtr<SWidget> ParentContent = OwnerTab->GetContent();
				TSharedPtr<SWidget> CurrentWidget = FocusedWidget;
				
				// 手动检查父子关系，因为 SWidget::IsDescendantOf 不是公开 API
				while (CurrentWidget.IsValid())
				{
					if (CurrentWidget == ParentContent)
					{
						bIsDescendant = true;
						break;
					}
					CurrentWidget = CurrentWidget->GetParentWidget();
				}
			}

			if (bIsDescendant)
			{
				UE_LOG(LogTemp, Log, TEXT("Found active asset editor for: %s"), *Asset->GetName());
				
				TArray<FAssetData> AssetsToTranslate;
				FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
				IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
				
				// Iterate all edited assets to find those belonging to this editor instance
				// This avoids using GetEditingObjects() which might be protected or unavailable in IAssetEditorInstance
				for (UObject* EditedAsset : EditedAssets)
				{
					// 再次检查：排除蓝图类型
					if (Cast<UBlueprint>(EditedAsset))
					{
						continue;
					}
					
					if (AssetEditorSubsystem->FindEditorForAsset(EditedAsset, false) == EditorInstance)
					{
						FAssetData AssetData = LanguageOneAssetDataHelper::GetAssetByObjectPath(AssetRegistry, FSoftObjectPath(EditedAsset));
						if (AssetData.IsValid())
						{
							AssetsToTranslate.Add(AssetData);
						}
					}
				}

				if (AssetsToTranslate.Num() > 0)
				{
					// 编辑器中触发，开启静默模式，开启Toggle逻辑(自动判断还原)
					// 注意：目前 TranslateSelectedAssets 内部没有实现 Toggle 逻辑，
					// 但我们传 true 进去作为 bIsFromEditor 标志，
					// 在 TranslateSelectedAssets 内部我们可以根据此标志决定行为
					FAssetTranslator::TranslateSelectedAssets(AssetsToTranslate, true);
					return true;
				}
			}
		}
	}

	return false;
}

void FLanguageOneModule::TranslateSelectedNodes()
{
	// 收集所有可能的选中节点（使用多种方法）
	TSet<UEdGraphNode*> NodesToTranslate;
	bool bTranslatingAllNodes = false;  // 标记是翻译全部还是选中的
	
	UE_LOG(LogTemp, Log, TEXT("TranslateSelectedNodes: Starting node detection..."));
	
	// 方法1: 尝试从当前焦点的 GraphPanel 获取
	if (FSlateApplication::IsInitialized())
	{
		TSharedPtr<SWidget> FocusedWidget = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (FocusedWidget.IsValid())
		{
			UE_LOG(LogTemp, Log, TEXT("Found focused widget: %s"), *FocusedWidget->GetTypeAsString());
			
			TSharedPtr<SWidget> CurrentWidget = FocusedWidget;
			const int32 MaxDepth = 50; // 增加深度
			int32 Depth = 0;
			
			while (CurrentWidget.IsValid() && Depth < MaxDepth)
			{
				FName WidgetType = CurrentWidget->GetType();
				FString WidgetTypeName = WidgetType.ToString();
				
				if (WidgetTypeName.Contains(TEXT("GraphPanel")) || WidgetType == FName("SGraphPanel"))
				{
					TSharedPtr<SGraphPanel> GraphPanel = StaticCastSharedPtr<SGraphPanel, SWidget>(CurrentWidget);
					if (GraphPanel.IsValid())
					{
						FGraphPanelSelectionSet SelectedNodes = GraphPanel->SelectionManager.GetSelectedNodes();
						
						if (SelectedNodes.Num() > 0)
						{
							// 有选中的节点，只翻译选中的
							UE_LOG(LogTemp, Log, TEXT("Found GraphPanel with %d selected nodes"), SelectedNodes.Num());
							
							for (UObject* Obj : SelectedNodes)
							{
								if (UEdGraphNode* Node = Cast<UEdGraphNode>(Obj))
								{
									NodesToTranslate.Add(Node);
								}
							}
						}
						else
						{
							// 没有选中节点，翻译当前图表的所有节点
							bTranslatingAllNodes = true;
							UEdGraph* Graph = GraphPanel->GetGraphObj();
							if (Graph)
							{
								UE_LOG(LogTemp, Log, TEXT("No selection, translating all nodes in graph: %s"), *Graph->GetName());
								
								for (UEdGraphNode* Node : Graph->Nodes)
								{
									if (Node && !Node->NodeComment.IsEmpty())
									{
										NodesToTranslate.Add(Node);
									}
								}
								
								UE_LOG(LogTemp, Log, TEXT("Found %d nodes with comments in graph"), NodesToTranslate.Num());
							}
						}
						break;
					}
				}
				
				CurrentWidget = CurrentWidget->GetParentWidget();
				Depth++;
			}
			
			UE_LOG(LogTemp, Log, TEXT("Widget tree traversal depth: %d"), Depth);
		}
	}
	
	// 方法2: 尝试从所有打开的窗口查找 GraphEditor
	if (NodesToTranslate.Num() == 0 && FSlateApplication::IsInitialized())
	{
		UE_LOG(LogTemp, Log, TEXT("Method 1 failed, trying method 2..."));
		
		TArray<TSharedRef<SWindow>> Windows;
		FSlateApplication::Get().GetAllVisibleWindowsOrdered(Windows);
		
		for (TSharedRef<SWindow> Window : Windows)
		{
			TSharedRef<const SWidget> WindowContent = Window->GetContent();
			
			// 递归查找 GraphPanel
			TArray<TSharedRef<const SWidget>> WidgetsToCheck;
			WidgetsToCheck.Add(WindowContent);
			
			while (WidgetsToCheck.Num() > 0 && NodesToTranslate.Num() == 0)
			{
				TSharedRef<const SWidget> Widget = WidgetsToCheck.Pop();
				FName WidgetType = Widget->GetType();
				FString WidgetTypeName = WidgetType.ToString();
				
				if (WidgetTypeName.Contains(TEXT("GraphPanel")) || WidgetType == FName("SGraphPanel"))
				{
					// 移除 const 限定符以便调用非 const 方法
					TSharedRef<SWidget> MutableWidget = ConstCastSharedRef<SWidget>(Widget);
					TSharedRef<SGraphPanel> GraphPanelRef = StaticCastSharedRef<SGraphPanel>(MutableWidget);
					TSharedPtr<SGraphPanel> GraphPanel = GraphPanelRef;
					if (GraphPanel.IsValid())
					{
						FGraphPanelSelectionSet SelectedNodes = GraphPanel->SelectionManager.GetSelectedNodes();
						
						if (SelectedNodes.Num() > 0)
						{
							// 有选中的节点
							UE_LOG(LogTemp, Log, TEXT("Found GraphPanel with %d selected nodes"), SelectedNodes.Num());
							
							for (UObject* Obj : SelectedNodes)
							{
								if (UEdGraphNode* Node = Cast<UEdGraphNode>(Obj))
								{
									NodesToTranslate.Add(Node);
								}
							}
						}
						else
						{
							// 没有选中，翻译整个图表
							bTranslatingAllNodes = true;
							UEdGraph* Graph = GraphPanel->GetGraphObj();
							if (Graph)
							{
								UE_LOG(LogTemp, Log, TEXT("No selection in method 2, translating all nodes in graph"));
								
								for (UEdGraphNode* Node : Graph->Nodes)
								{
									if (Node && !Node->NodeComment.IsEmpty())
									{
										NodesToTranslate.Add(Node);
									}
								}
							}
						}
						break;
					}
				}
				
				// 添加子 Widget 到检查列表（需要移除 const）
				TSharedRef<SWidget> MutableWidgetForChildren = ConstCastSharedRef<SWidget>(Widget);
				FChildren* Children = MutableWidgetForChildren->GetChildren();
				if (Children)
				{
					for (int32 i = 0; i < Children->Num(); ++i)
					{
						WidgetsToCheck.Add(Children->GetChildAt(i));
					}
				}
			}
		}
	}
	
	if (bTranslatingAllNodes)
	{
		UE_LOG(LogTemp, Log, TEXT("Translating ALL nodes in graph: Total %d nodes with comments"), NodesToTranslate.Num());
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("Translating SELECTED nodes: Total %d nodes"), NodesToTranslate.Num());
	}
	
	// 分类节点：已翻译的和未翻译的
	TArray<UEdGraphNode*> TranslatedNodes;
	TArray<UEdGraphNode*> UntranslatedNodes;
	
	for (UEdGraphNode* Node : NodesToTranslate)
	{
		if (Node && !Node->NodeComment.IsEmpty())
		{
			if (IsNodeTranslated(Node))
			{
				TranslatedNodes.Add(Node);
				UE_LOG(LogTemp, Log, TEXT("Already translated node: %s"), *Node->GetName());
			}
			else
			{
				UntranslatedNodes.Add(Node);
				UE_LOG(LogTemp, Log, TEXT("Node to translate: %s, Comment: %s"), *Node->GetName(), *Node->NodeComment.Left(50));
			}
		}
	}
	
	UE_LOG(LogTemp, Log, TEXT("Translated nodes: %d, Untranslated nodes: %d"), TranslatedNodes.Num(), UntranslatedNodes.Num());
	
	// 如果有已翻译的节点，优先还原
	if (TranslatedNodes.Num() > 0)
	{
		for (UEdGraphNode* Node : TranslatedNodes)
		{
			RestoreNodeComment(Node);
		}
		
		UE_LOG(LogTemp, Log, TEXT("Restored %d node comments"), TranslatedNodes.Num());
		return;
	}
	
	// 如果没有找到有注释的节点
	if (UntranslatedNodes.Num() == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("No comments to translate. Total nodes: %d"), NodesToTranslate.Num());
		return;
	}

	// 开始翻译未翻译的节点
	int32 TotalCount = UntranslatedNodes.Num();
	int32 CurrentIndex = 0;

	for (UEdGraphNode* Node : UntranslatedNodes)
	{
		FString NodeComment = Node->NodeComment;
		
		// 保存原始注释
		OriginalComments.Add(TWeakObjectPtr<UEdGraphNode>(Node), NodeComment);
		
		CurrentIndex++;
		int32 IndexCapture = CurrentIndex; // 按值捕获索引用于日志
		UE_LOG(LogTemp, Log, TEXT("Translating comment %d/%d"), IndexCapture, TotalCount);

		// 使用 TWeakObjectPtr 安全地捕获节点指针
		TWeakObjectPtr<UEdGraphNode> WeakNode(Node);
		FCommentTranslator::TranslateText(
			NodeComment,
			FOnTranslationComplete::CreateLambda([WeakNode, NodeComment, IndexCapture](const FString& TranslatedText)
					{
						// 检查节点是否仍然有效
						if (!WeakNode.IsValid())
						{
							UE_LOG(LogTemp, Warning, TEXT("Node was destroyed before translation completed"));
							return;
						}
						
					UEdGraphNode* NodeToModify = WeakNode.Get();
					const FString NewComment = GetDefault<ULanguageOneSettings>()->FormatBilingual(NodeComment, TranslatedText);

						NodeToModify->Modify();
						NodeToModify->NodeComment = NewComment;
						NodeToModify->GetGraph()->NotifyGraphChanged();

						UE_LOG(LogTemp, Log, TEXT("Comment %d translated successfully"), IndexCapture);
					}),
					FOnTranslationError::CreateLambda([IndexCapture](const FString& ErrorMessage)
					{
						// Each line is picked on its own, so the heading and the provider's message both follow the editor language.
						FAssetTranslatorUI::ShowErrorNotification(FString(TEXT("注释翻译失败 | Comment translation failed\n")) + ErrorMessage);

						UE_LOG(LogTemp, Error, TEXT("Translation %d failed: %s"), IndexCapture, *ErrorMessage);
					})
				);
	}
}

bool FLanguageOneModule::IsNodeTranslated(UEdGraphNode* Node)
{
	if (!Node)
	{
		return false;
	}
	
	TWeakObjectPtr<UEdGraphNode> WeakNode(Node);
	return OriginalComments.Contains(WeakNode);
}

void FLanguageOneModule::RestoreNodeComment(UEdGraphNode* Node)
{
	if (!Node)
	{
		return;
	}
	
	TWeakObjectPtr<UEdGraphNode> WeakNode(Node);
	if (FString* OriginalComment = OriginalComments.Find(WeakNode))
	{
		Node->Modify();
		Node->NodeComment = *OriginalComment;
		Node->GetGraph()->NotifyGraphChanged();
		
		// 从映射中移除
		OriginalComments.Remove(WeakNode);
		
		UE_LOG(LogTemp, Log, TEXT("Restored comment for node: %s"), *Node->GetName());
	}
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FLanguageOneModule, LanguageOne)