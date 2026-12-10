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
	Nothing,      // ran, but there was nothing to translate
};

/** One asset in the list and what the last operation did to it. */
struct FAssetTranslationRow
{
	FAssetData Asset;
	bool bSupported = false;

	EAssetTranslationOp LastOp = EAssetTranslationOp::None;
	bool bLoadFailed = false;
	/** Clear Original has no step for this type yet (only String Table and Data Table have one). */
	bool bClearSkipped = false;
	/** The requests sent while the last operation ran on this asset. */
	TSharedPtr<FTranslationTally> Tally;

	EAssetRowState GetState() const;
};

/**
 * The Asset Translation tab: a list of assets, what each translation run did to every one of them, and the actions.
 * Laid out like Asset Doctor One: top bar, summary bar, search, list, banner, footer.
 */
class SAssetTranslationPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAssetTranslationPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Replaces the list. */
	void SetAssets(const TArray<FAssetData>& Assets);
	/** Adds the assets that are not in the list yet. */
	void AddAssets(const TArray<FAssetData>& Assets);

	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

private:
	using FRowPtr = TSharedPtr<FAssetTranslationRow>;

	// Building
	TSharedRef<SWidget> MakeTopBar();
	TSharedRef<SWidget> MakeAddMenu();
	TSharedRef<SWidget> MakeSummaryBar();
	TSharedRef<SWidget> MakeStateToggle(EAssetRowState State, const FText& Label, const FLinearColor& Color);
	TSharedRef<SWidget> MakeFilterBar();
	TSharedRef<SWidget> MakeEmptyState();
	TSharedRef<SWidget> MakeBanner();
	TSharedRef<SWidget> MakeFooter();
	TSharedRef<SWidget> MakeMoreMenu();
	TSharedRef<ITableRow> MakeRow(FRowPtr Row, const TSharedRef<STableViewBase>& Owner);
	TSharedPtr<SWidget> MakeContextMenu();

	// State
	void RebuildVisibleRows();
	bool PassesFilter(const FAssetTranslationRow& Row) const;
	bool IsWorking() const;
	int32 NumSupported() const;
	int32 CountState(EAssetRowState State) const;
	/** Sent, succeeded and failed requests of the last run, over all rows. */
	FTranslationTally SumTallies() const;
	FText GetHeadline() const;
	FText GetSubline() const;
	FText GetFooterText() const;
	TOptional<float> GetRunProgress() const;

	// Actions
	void AddContentBrowserSelection();
	void RemoveUnsupported();
	void ClearList();
	void RemoveSelected();
	void Run(EAssetTranslationOp Op);
	void ConfirmAndClearOriginal();
	void SaveModifiedAssets();
	void OpenAsset(const FAssetTranslationRow& Row) const;
	void ShowInContentBrowser(const TArray<FRowPtr>& Rows) const;
	void OpenSettings() const;

	TArray<FRowPtr> Rows;
	TArray<FRowPtr> VisibleRows;
	TSharedPtr<SListView<FRowPtr>> ListView;

	EAssetTranslationOp LastRunOp = EAssetTranslationOp::None;
	TOptional<EAssetRowState> StateFilter;
	FString SearchText;
	/** Set by any run: the assets are changed in memory and nothing saves them for the user. */
	bool bUnsavedChanges = false;
};
