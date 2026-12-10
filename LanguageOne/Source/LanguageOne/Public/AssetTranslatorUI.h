// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"

/**
 * The plugin's editor UI outside the blueprint graph: the Asset Translation tab (Tools menu and the
 * Content Browser right-click menu), its confirmation dialog, and notifications.
 * Messages are written as "中文 | English"; only the half for the editor language is shown.
 */
class LANGUAGEONE_API FAssetTranslatorUI
{
public:
	/** Registers the Asset Translation tab under Tools. Call once at startup. */
	static void RegisterTab();
	static void UnregisterTab();

	/** Opens (or focuses) the Asset Translation tab with these assets in its list. */
	static void OpenAssetTranslation(const TArray<FAssetData>& Assets);

	/** Modal question before Clear Original. True when the user confirms. */
	static bool ConfirmClearOriginal(int32 AssetCount);

	/** Asks before translating, when "Confirm Before Translation" is on in the settings. */
	static bool ConfirmTranslate(int32 AssetCount);

	static void ShowInfoNotification(const FString& Message);
	static void ShowWarningNotification(const FString& Message);
	static void ShowErrorNotification(const FString& Message);
};
