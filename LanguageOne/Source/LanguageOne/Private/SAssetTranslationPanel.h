// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "CommentTranslator.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

enum class EAssetTranslationOp : uint8
{
	None,
	Translate,
	Restore,
	Clear,
};

/** How a row reads after the last operation. Derived, never stored. */
enum class EAssetRowState : uint8
{
	Waiting,      // added, nothing run yet
	Unsupported,  // this asset type has no text the plugin translates
	Working,      // translation requests still out
	Done,
	Partial,      // some requests failed
	Failed,
	Nothing,      // ran, but there was nothing to translate or restore
};

/** One asset in the list and what the last operation did to it. */
struct FAssetTranslationRow
{
	FAssetData Asset;
	bool bSupported = false;
	/** Readable type name, e.g. "Data Table". */
	FText TypeName;

	EAssetTranslationOp LastOp = EAssetTranslationOp::None;
	bool bLoadFailed = false;
	/** Texts whose original the last Clear Original removed. */
	int32 NumCleared = 0;
	/** The texts the last operation touched on this asset. */
	TSharedPtr<FTranslationTally> Tally;

	EAssetRowState GetState() const;
};

/** One line of the entry list: a text of the selected asset. Points into the row's tally, which only grows. */
struct FAssetTranslationEntryView
{
	TSharedPtr<FTranslationTally> Tally;
	int32 Index = INDEX_NONE;

	const FTranslationEntry& Get() const { return Tally->Entries[Index]; }
};

/**
 * The Asset Translation tab. Follows docs/design/asset-translation-panel.md:
 * top bar, how to translate, status bar, asset list, entries of the selected asset, banner, footer.
 */
class SAssetTranslationPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAssetTranslationPanel) {}
	SLATE_END_ARGS()

	virtual ~SAssetTranslationPanel();
	void Construct(const FArguments& InArgs);

	/** Replaces the list, unless a translation is still running. */
	void SetAssets(const TArray<FAssetData>& Assets);
	/** Adds the assets that are not in the list yet. */
	void AddAssets(const TArray<FAssetData>& Assets);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	/** Runs Op on every supported asset, or only on OnlyRows when given. */
	void Run(EAssetTranslationOp Op, const TArray<TSharedPtr<FAssetTranslationRow>>* OnlyRows = nullptr);

private:
	using FRowPtr = TSharedPtr<FAssetTranslationRow>;
	using FEntryPtr = TSharedPtr<FAssetTranslationEntryView>;

	enum class EBanner : uint8 { None, AllFailed, Unsaved, SaveIncomplete };

	// Building
	TSharedRef<SWidget> MakeTopBar();
	TSharedRef<SWidget> MakeAddMenu();
	TSharedRef<SWidget> MakeHowBar();
	TSharedRef<SWidget> MakeLanguageMenu();
	TSharedRef<SWidget> MakeProviderMenu();
	TSharedRef<SWidget> MakeStatusBar();
	TSharedRef<SWidget> MakeStateToggle(EAssetRowState State, const TAttribute<FText>& Label, const FLinearColor& Color);
	TSharedRef<SWidget> MakeAssetList();
	TSharedRef<SWidget> MakeEntryList();
	TSharedRef<SWidget> MakeEmptyState();
	TSharedRef<SWidget> MakeBanner();
	TSharedRef<SWidget> MakeFooter();
	TSharedRef<SWidget> MakeMoreMenu();
	TSharedRef<ITableRow> MakeRow(FRowPtr Row, const TSharedRef<STableViewBase>& Owner);
	TSharedRef<ITableRow> MakeEntryRow(FEntryPtr Entry, const TSharedRef<STableViewBase>& Owner);
	TSharedPtr<SWidget> MakeContextMenu();
	TSharedPtr<SWidget> MakeEntryContextMenu();

	// State
	void RebuildVisibleRows();
	void RebuildEntries();
	bool PassesFilter(const FAssetTranslationRow& Row) const;
	bool IsWorking() const;
	int32 NumSupported() const;
	int32 CountState(EAssetRowState State) const;
	TArray<FRowPtr> RowsWithFailures() const;
	/** Requests and restored texts of the last operation, over all rows. */
	FTranslationTally SumTallies() const;
	int32 SumRestored() const;
	/** Assets the last operation touched that are changed and not saved. */
	TArray<UPackage*> UnsavedPackages() const;
	EBanner GetBanner() const;
	FText GetHeadline() const;
	FSlateColor GetHeadlineColor() const;
	FText GetFooterText() const;
	FText GetEntriesTitle() const;
	FText GetEntriesPlaceholder() const;
	/** Why Translate cannot run right now, or empty when it can. */
	FText GetTranslateBlocker() const;
	/** Why the selected service cannot translate yet (a key is missing), or empty. */
	FText GetMissingKeyReason() const;
	TOptional<float> GetRunProgress() const;
	int64 ComputeChangeSignature() const;

	// Actions
	void AddContentBrowserSelection();
	void RemoveUnsupported();
	void ClearList();
	void RemoveSelected();
	void StartTranslate(bool bOnlyFailed);
	void ConfirmAndClearOriginal();
	void SaveModifiedAssets();
	void OpenAsset(const FAssetTranslationRow& Row) const;
	void ShowInContentBrowser(const TArray<FRowPtr>& Rows) const;
	void OpenSettings() const;

	TArray<FRowPtr> Rows;
	TArray<FRowPtr> VisibleRows;
	TSharedPtr<SListView<FRowPtr>> ListView;

	TArray<FEntryPtr> Entries;
	TSharedPtr<SListView<FEntryPtr>> EntryListView;
	FDelegateHandle CultureChangedHandle;
	void OnCultureChanged();
	bool bOnlyFailedEntries = false;

	EAssetTranslationOp LastRunOp = EAssetTranslationOp::None;
	TOptional<EAssetRowState> StateFilter;
	FString SearchText;
	bool bBannerDismissed = false;
	bool bSaveAttempted = false;
	/** Changes when any result comes in, so the lists refresh only then. */
	int64 LastChangeSignature = 0;
};
