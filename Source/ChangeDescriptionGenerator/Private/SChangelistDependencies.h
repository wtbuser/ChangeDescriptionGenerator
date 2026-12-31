#pragma once

#include "CoreMinimal.h"
#include "ChangelistDependencies.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SWindow;
class ITableRow;
class STableViewBase;

/**
 * Lists the assets a changelist references that wouldn't be submitted with it (not in source control, or in another
 * changelist), with a checkbox each, and pulls the checked ones into the changelist: marks them for add when needed
 * and moves them. This is what makes the engine's "is referenced and must also be added to revision control" error go
 * away.
 */
class SChangelistDependencies : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SChangelistDependencies)
		: _HasDependencies(false)
	{}
		/** All pending changelists, the default one included. */
		SLATE_ARGUMENT(TArray<FPendingChangelistInfo>, Changelists)
		/** The changelist to check first (its name). */
		SLATE_ARGUMENT(FString, TargetChangelist)
		/** Already computed for TargetChangelist, to show without checking again. Checked when empty. */
		SLATE_ARGUMENT(TArray<FMissingDependency>, Dependencies)
		SLATE_ARGUMENT(bool, HasDependencies)
		/** Called after files were pulled in. */
		SLATE_EVENT(FSimpleDelegate, OnPulled)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static TSharedRef<SChangelistDependencies> OpenWindow(const FArguments& InArgs);

	TSharedPtr<SWindow> GetWindow() const { return Window.Pin(); }

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	struct FItem
	{
		FMissingDependency Dependency;
		bool bChecked = true;
	};
	using FItemPtr = TSharedPtr<FItem>;
	using FChangelistPtr = TSharedPtr<FPendingChangelistInfo>;

	void Check();
	void SetDependencies(const TArray<FMissingDependency>& Dependencies);
	TSharedRef<ITableRow> GenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<SWidget> GenerateChangelistItem(FChangelistPtr Item);
	FText GetHeaderText() const;
	FText GetPullText() const;
	int32 GetCheckedCount() const;
	FReply OnPull();
	void Close();

	TArray<FPendingChangelistInfo> AllChangelists;
	TArray<FChangelistPtr> ChangelistOptions;
	FChangelistPtr Target;
	TArray<FItemPtr> Items;
	TSharedPtr<SListView<FItemPtr>> List;
	FText ErrorText;
	bool bChecked = false;
	FSimpleDelegate OnPulled;
	TWeakPtr<SWindow> Window;
};
