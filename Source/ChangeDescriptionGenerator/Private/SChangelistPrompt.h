#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"
#include "ChangelistDependencies.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class SChangelistDescriptionEditor;
class SWindow;
class ITableRow;
class STableViewBase;

enum class EChangelistPromptMode : uint8
{
	/** Files just landed in the default changelist: move them to an existing or a new changelist, or leave them. */
	SortFiles,
	/** Create a new changelist, optionally taking files from the default changelist. */
	NewChangelist,
	/** Change the description of an existing pending changelist. */
	EditDescription,
};

DECLARE_DELEGATE_OneParam(FOnChangelistPromptFinished, const FChangelistPromptResult&);

/** The window that asks where files go, and writes (or rewrites) changelist descriptions. */
class SChangelistPrompt : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SChangelistPrompt)
		: _Mode(EChangelistPromptMode::SortFiles)
		, _FilesChecked(true)
	{}
		SLATE_ARGUMENT(EChangelistPromptMode, Mode)
		SLATE_ARGUMENT(TArray<FChangelistFile>, Files)
		/** Whether the files start checked. */
		SLATE_ARGUMENT(bool, FilesChecked)
		/** The pending changelists, as last reported by source control. The default changelist is skipped. */
		SLATE_ARGUMENT(TArray<FPendingChangelistInfo>, Changelists)
		/** The changelist selected first (its name): the suggested one when sorting, the one to edit when editing. */
		SLATE_ARGUMENT(FString, PreferredChangelist)
		/** Why PreferredChangelist is suggested, shown under the picker (e.g. "has other changes to Arena"). */
		SLATE_ARGUMENT(FString, PreferredReason)
		/** What a new changelist's description starts with. Defaults to the project's description template. */
		SLATE_ARGUMENT(FString, InitialDescription)
		SLATE_EVENT(FOnChangelistPromptFinished, OnFinished)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Opens the prompt in its own window. */
	static TSharedRef<SChangelistPrompt> OpenWindow(const FArguments& InArgs);

	EChangelistPromptMode GetMode() const { return Mode; }

	/** More files arrived while the window is open. */
	void AddFiles(const TArray<FChangelistFile>& Files, bool bChecked);

	/** Replaces the list of existing changelists, keeping the selection when it still exists. */
	void SetChangelists(const TArray<FPendingChangelistInfo>& Changelists);

	TSharedPtr<SWindow> GetWindow() const { return Window.Pin(); }

	/** Closes the window as if "Leave in Default" was clicked. */
	void Dismiss();

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	/** Edit mode: append to the current description, or rewrite it. */
	enum class EEditMode : uint8
	{
		AddTo,
		Replace,
	};

	enum class ETarget : uint8
	{
		Existing,
		New,
		Leave,
	};

	/** A file, or a level grouping the level file and its World Partition actors. */
	struct FFileItem
	{
		FChangelistFile File;
		bool bChecked = true;

		bool bIsGroup = false;
		/** A file shown under its level's group. */
		bool bInGroup = false;
		FString GroupLabel;
		TArray<TSharedPtr<FFileItem>> Children;
	};
	using FFileItemPtr = TSharedPtr<FFileItem>;
	using FChangelistPtr = TSharedPtr<FPendingChangelistInfo>;

	/** A file the checked files reference that wouldn't be submitted with them, offered to move along. */
	struct FDependencyItem
	{
		FMissingDependency Dependency;
		bool bChecked = true;
	};
	using FDependencyItemPtr = TSharedPtr<FDependencyItem>;

	void CheckDependencies();
	EActiveTimerReturnType HandleDependencyTimer(double CurrentTime, float DeltaTime);
	TSharedRef<ITableRow> GenerateDependencyRow(FDependencyItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	FText GetDependencyHeaderText() const;
	FSlateColor GetDependencyHeaderColor() const;
	TArray<FMissingDependency> GetCheckedDependencies() const;
	int32 GetRequiredDependencyCount() const;

	void RebuildTree();
	TSharedRef<ITableRow> GenerateFileRow(FFileItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	void GetFileChildren(FFileItemPtr Item, TArray<FFileItemPtr>& OutChildren);
	TSharedRef<SWidget> MakeTargetRadio(ETarget InTarget, const FText& Label, TSharedRef<SWidget> Extra);
	TSharedRef<SWidget> MakeChangelistCombo();
	TSharedRef<SWidget> GenerateChangelistItem(FChangelistPtr Item);
	void HandleChangelistSelected(FChangelistPtr Item, ESelectInfo::Type SelectInfo);
	FText GetSelectedChangelistText() const;
	FText GetSuggestionText() const;

	TArray<FChangelistFile> GetCheckedFiles() const;
	TArray<FChangelistFile> GetAllFiles() const;
	FText GetHeaderText() const;
	FText GetConfirmText() const;
	bool CanConfirm() const;
	FReply OnConfirm();
	FReply OnLeave();
	void Finish(const FChangelistPromptResult& Result, bool bCloseWindow);
	void SetAllChecked(bool bChecked);
	void SetEditMode(EEditMode NewMode);
	/** The current description with Added appended on a new line. */
	static FString AppendDescription(const FString& Current, const FString& Added);
	FString GetSelectedDescription() const;

	EChangelistPromptMode Mode = EChangelistPromptMode::SortFiles;
	ETarget Target = ETarget::New;
	bool bSticky = false;
	bool bFinished = false;
	FText ErrorText;
	FString PreferredName;
	FString PreferredReason;
	/** Edit mode: the changelist whose description is in the editor. */
	FString LoadedChangelistName;
	EEditMode EditMode = EEditMode::AddTo;

	/** Every file, flat. */
	TArray<FFileItemPtr> FileItems;
	/** What the tree shows: ungrouped files and level groups. */
	TArray<FFileItemPtr> RootItems;
	/** Level groups by level package name, kept across rebuilds so they keep their expansion state. */
	TMap<FString, FFileItemPtr> GroupItems;
	TSharedPtr<STreeView<FFileItemPtr>> FileTree;

	TArray<FChangelistPtr> ChangelistOptions;
	/** Every pending changelist, the default one included, to say where referenced files are. */
	TArray<FPendingChangelistInfo> AllChangelists;

	TArray<FDependencyItemPtr> DependencyItems;
	TSharedPtr<SListView<FDependencyItemPtr>> DependencyList;
	bool bDependenciesChecked = false;
	/** Files were added since the last check. */
	bool bDependenciesStale = false;
	FChangelistPtr SelectedChangelist;
	TSharedPtr<SComboBox<FChangelistPtr>> ChangelistCombo;
	TSharedPtr<SChangelistDescriptionEditor> DescriptionEditor;
	FOnChangelistPromptFinished OnFinished;
	TWeakPtr<SWindow> Window;
};
