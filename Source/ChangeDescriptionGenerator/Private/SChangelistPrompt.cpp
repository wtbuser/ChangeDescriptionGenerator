#include "SChangelistPrompt.h"

#include "ChangeDescriptionGeneratorModule.h"
#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "ChangelistSuggestions.h"
#include "SChangelistDescriptionEditor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

namespace ChangelistPromptPrivate
{
	/** Level groups with more files than this start collapsed. */
	static constexpr int32 MaxExpandedGroupSize = 10;
}

void SChangelistPrompt::Construct(const FArguments& InArgs)
{
	Mode = InArgs._Mode;
	OnFinished = InArgs._OnFinished;
	PreferredName = InArgs._PreferredChangelist;
	PreferredReason = InArgs._PreferredReason;

	for (const FChangelistFile& File : InArgs._Files)
	{
		TSharedRef<FFileItem> Item = MakeShared<FFileItem>();
		Item->File = File;
		Item->bChecked = InArgs._FilesChecked;
		FileItems.Add(Item);
	}

	SetChangelists(InArgs._Changelists);
	Target = Mode == EChangelistPromptMode::EditDescription ? ETarget::Existing : ETarget::New;
	if (Mode != EChangelistPromptMode::NewChangelist && !PreferredName.IsEmpty())
	{
		for (const FChangelistPtr& Option : ChangelistOptions)
		{
			if (Option->Name == PreferredName)
			{
				SelectedChangelist = Option;
				Target = ETarget::Existing;
				break;
			}
		}
	}

	const bool bSorting = Mode == EChangelistPromptMode::SortFiles;
	const bool bEditing = Mode == EChangelistPromptMode::EditDescription;

	FString InitialDescription = InArgs._InitialDescription;
	if (bEditing)
	{
		// "Add to" (the default) starts empty: what is written is appended to the current description.
		InitialDescription = EditMode == EEditMode::Replace && SelectedChangelist.IsValid() ? SelectedChangelist->Description : FString();
		LoadedChangelistName = SelectedChangelist.IsValid() ? SelectedChangelist->Name : FString();
	}
	else if (InitialDescription.IsEmpty())
	{
		InitialDescription = GetDefault<UChangeDescriptionGeneratorProjectSettings>()->DescriptionTemplate;
	}

	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);

	// Header.
	Content->AddSlot()
	.AutoHeight()
	.Padding(0.f, 0.f, 0.f, 8.f)
	[
		SNew(STextBlock)
		.Text(this, &SChangelistPrompt::GetHeaderText)
		.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
		.AutoWrapText(true)
	];

	// Files.
	if (!bEditing)
	{
		Content->AddSlot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			.Visibility_Lambda([this]() { return FileItems.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(bSorting
					? LOCTEXT("FilesLabel", "Files:")
					: LOCTEXT("FilesLabelNew", "Files in the default changelist (check the ones to move into the new changelist):"))
				.AutoWrapText(true)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(SHyperlink)
				.Text(LOCTEXT("CheckAll", "All"))
				.OnNavigate(this, &SChangelistPrompt::SetAllChecked, true)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(SHyperlink)
				.Text(LOCTEXT("CheckNone", "None"))
				.OnNavigate(this, &SChangelistPrompt::SetAllChecked, false)
			]
		];

		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 8.f)
		[
			SNew(SBox)
			.MaxDesiredHeight(190.f)
			.Visibility_Lambda([this]() { return FileItems.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
				.Padding(2.f)
				[
					SAssignNew(FileTree, STreeView<FFileItemPtr>)
					.TreeItemsSource(&RootItems)
					.OnGenerateRow(this, &SChangelistPrompt::GenerateFileRow)
					.OnGetChildren(this, &SChangelistPrompt::GetFileChildren)
					.SelectionMode(ESelectionMode::None)
				]
			]
		];
		RebuildTree();

		// What the checked files reference that wouldn't be submitted with them: previewed, and moved along when checked.
		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(SVerticalBox)
			.Visibility_Lambda([this]() { return FileItems.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &SChangelistPrompt::GetDependencyHeaderText)
					.ColorAndOpacity(this, &SChangelistPrompt::GetDependencyHeaderColor)
					.AutoWrapText(true)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 0.f, 0.f)
				[
					SNew(SHyperlink)
					.Text_Lambda([this]() { return bDependenciesChecked ? LOCTEXT("DependenciesCheckAgain", "Check Again") : LOCTEXT("DependenciesCheckNow", "Check Dependencies"); })
					.ToolTipText(LOCTEXT("DependenciesCheckTooltip", "Look for assets the checked files reference that wouldn't be submitted with them: not in source control yet, or marked for add in another changelist."))
					.OnNavigate(this, &SChangelistPrompt::CheckDependencies)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.Text(LOCTEXT("OpenGatherDependencies", "Gather Missing Dependencies..."))
					.ToolTipText(LOCTEXT("OpenGatherDependenciesTooltip", "Open the full Missing Dependencies window for a changelist: everything it references, the files already in it included, that wouldn't be submitted with it."))
					.OnClicked_Lambda([this]()
					{
						const FString Preferred = Target == ETarget::Existing && SelectedChangelist.IsValid() ? SelectedChangelist->Name : FString();
						FChangeDescriptionGeneratorModule::Get().OpenDependenciesWindow(Preferred);
						return FReply::Handled();
					})
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SBox)
				.MaxDesiredHeight(130.f)
				.Visibility_Lambda([this]() { return DependencyItems.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
					.Padding(2.f)
					[
						SAssignNew(DependencyList, SListView<FDependencyItemPtr>)
						.ListItemsSource(&DependencyItems)
						.OnGenerateRow(this, &SChangelistPrompt::GenerateDependencyRow)
						.SelectionMode(ESelectionMode::None)
					]
				]
			]
		];
	}

	if (bSorting)
	{
		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("SendTo", "Send the checked files to:"))
		];

		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 2.f)
		[
			MakeTargetRadio(ETarget::Existing, LOCTEXT("ExistingChangelist", "An existing changelist"), MakeChangelistCombo())
		];
	}
	else if (bEditing)
	{
		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("EditChangelistLabel", "Changelist:"))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				MakeChangelistCombo()
			]
		];

		// Add to, or replace, the current description.
		auto MakeEditModeRadio = [this](EEditMode InMode, const FText& Label, const FText& Tooltip) -> TSharedRef<SWidget>
		{
			return SNew(SCheckBox)
				.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
				.IsChecked_Lambda([this, InMode]() { return EditMode == InMode ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, InMode](ECheckBoxState) { SetEditMode(InMode); })
				.ToolTipText(Tooltip)
				[
					SNew(STextBlock)
					.Text(Label)
				];
		};
		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 6.f, 0.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 16.f, 0.f)
			[
				MakeEditModeRadio(EEditMode::AddTo, LOCTEXT("EditAddTo", "Add to the description"),
					LOCTEXT("EditAddToTooltip", "Keep the current description and append what you write below, on a new line."))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				MakeEditModeRadio(EEditMode::Replace, LOCTEXT("EditReplace", "Replace the description"),
					LOCTEXT("EditReplaceTooltip", "Edit the whole description: it is loaded below, and what is there when you save replaces it."))
			]
		];

		// The current description, for reference while adding to it.
		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(SVerticalBox)
			.Visibility_Lambda([this]() { return EditMode == EEditMode::AddTo ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("CurrentDescription", "Current description (what you write below is added after it):"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 2.f, 0.f, 0.f)
			[
				SNew(SBox)
				.MaxDesiredHeight(110.f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
					.Padding(6.f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							SNew(STextBlock)
							.Text_Lambda([this]()
							{
								const FString Current = GetSelectedDescription();
								return Current.IsEmpty() ? LOCTEXT("NoCurrentDescription", "(empty)") : FText::FromString(Current);
							})
							.AutoWrapText(true)
						]
					]
				]
			]
		];
	}

	// Why the changelist is suggested.
	Content->AddSlot()
	.AutoHeight()
	.Padding(bSorting ? 24.f : 0.f, 0.f, 0.f, 2.f)
	[
		SNew(STextBlock)
		.Text(this, &SChangelistPrompt::GetSuggestionText)
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.Visibility_Lambda([this]() { return GetSuggestionText().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
	];

	if (bSorting)
	{
		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 2.f)
		[
			MakeTargetRadio(ETarget::New, LOCTEXT("NewChangelistRadio", "A new changelist:"), SNullWidget::NullWidget)
		];
	}

	// The description, with the smart buttons.
	Content->AddSlot()
	.FillHeight(1.f)
	.Padding(bSorting ? 24.f : 0.f, 4.f, 0.f, 4.f)
	[
		SAssignNew(DescriptionEditor, SChangelistDescriptionEditor)
		.InitialText(InitialDescription)
		.OnGetFiles_Lambda([this]()
		{
			if (Mode == EChangelistPromptMode::EditDescription)
			{
				return SelectedChangelist.IsValid() ? SelectedChangelist->Files : TArray<FChangelistFile>();
			}
			// Describe the checked files; when none is checked, all of them.
			TArray<FChangelistFile> Files = GetCheckedFiles();
			return Files.Num() > 0 ? Files : GetAllFiles();
		})
		.OnTextChanged_Lambda([this]()
		{
			if (Mode != EChangelistPromptMode::EditDescription)
			{
				Target = ETarget::New;
			}
		})
	];

	if (bSorting)
	{
		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 2.f)
		[
			MakeTargetRadio(ETarget::Leave, LOCTEXT("LeaveRadio", "Leave them in the default changelist"), SNullWidget::NullWidget)
		];

		Content->AddSlot()
		.AutoHeight()
		.Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([this]() { return bSticky ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bSticky = State == ECheckBoxState::Checked; })
			.IsEnabled_Lambda([this]() { return Target != ETarget::Leave; })
			.ToolTipText(LOCTEXT("StickyTooltip", "Until the editor closes (or you pick Tools > Change Description Generator > Stop Auto-Sorting), files that land in the default changelist are moved to this changelist without asking."))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("Sticky", "Send new files to this changelist without asking, for the rest of the session"))
			]
		];
	}

	// Error.
	Content->AddSlot()
	.AutoHeight()
	.Padding(0.f, 6.f, 0.f, 0.f)
	[
		SNew(STextBlock)
		.Text_Lambda([this]() { return ErrorText; })
		.ColorAndOpacity(FLinearColor(0.95f, 0.35f, 0.30f))
		.AutoWrapText(true)
		.Visibility_Lambda([this]() { return ErrorText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
	];

	// Buttons.
	Content->AddSlot()
	.AutoHeight()
	.Padding(0.f, 10.f, 0.f, 0.f)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("CtrlEnter", "Ctrl+Enter to confirm. Shift+click a suggestion for its long form."))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.f, 0.f)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
			.Text(this, &SChangelistPrompt::GetConfirmText)
			.IsEnabled(this, &SChangelistPrompt::CanConfirm)
			.OnClicked(this, &SChangelistPrompt::OnConfirm)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.Text(bSorting ? LOCTEXT("LeaveButton", "Leave in Default") : LOCTEXT("CancelButton", "Cancel"))
			.OnClicked(this, &SChangelistPrompt::OnLeave)
		]
	];

	if (!bEditing && FileItems.Num() > 0 && GetDefault<UChangeDescriptionGeneratorSettings>()->bCheckDependenciesAfterMove)
	{
		// After the first frame, so the window shows right away.
		RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SChangelistPrompt::HandleDependencyTimer));
	}

	if (bEditing && EditMode == EEditMode::AddTo && DescriptionEditor.IsValid())
	{
		// Check the description as it will be once the addition is appended.
		DescriptionEditor->SetCheckPrefix(GetSelectedDescription());
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(12.f)
		[
			Content
		]
	];
}

TSharedRef<SChangelistPrompt> SChangelistPrompt::OpenWindow(const FArguments& InArgs)
{
	TSharedRef<SChangelistPrompt> Prompt = SArgumentNew(InArgs, SChangelistPrompt);

	FText Title;
	float Height = 560.f;
	switch (InArgs._Mode)
	{
	case EChangelistPromptMode::SortFiles:
		Title = LOCTEXT("SortTitle", "Which changelist?");
		Height = 700.f;
		break;
	case EChangelistPromptMode::EditDescription:
		Title = LOCTEXT("EditTitle", "Edit Changelist Description");
		Height = 480.f;
		break;
	default:
		Title = LOCTEXT("NewTitle", "New Changelist");
		break;
	}

	TSharedRef<SWindow> NewWindow = SNew(SWindow)
		.Title(Title)
		.ClientSize(FVector2D(720.f, Height))
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		.SizingRule(ESizingRule::UserSized)
		[
			Prompt
		];
	Prompt->Window = NewWindow;

	TWeakPtr<SChangelistPrompt> WeakPrompt = Prompt;
	NewWindow->SetOnWindowClosed(FOnWindowClosed::CreateLambda([WeakPrompt](const TSharedRef<SWindow>&)
	{
		// Closed with the title bar button: same as "Leave in Default" / "Cancel".
		if (TSharedPtr<SChangelistPrompt> Pinned = WeakPrompt.Pin())
		{
			if (!Pinned->bFinished)
			{
				Pinned->Finish(FChangelistPromptResult(), false);
			}
		}
	}));

	const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (RootWindow.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(NewWindow, RootWindow.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(NewWindow);
	}

	if (InArgs._Mode != EChangelistPromptMode::SortFiles && Prompt->DescriptionEditor.IsValid())
	{
		Prompt->DescriptionEditor->FocusTextBox();
	}
	return Prompt;
}

void SChangelistPrompt::AddFiles(const TArray<FChangelistFile>& Files, bool bChecked)
{
	if (Mode == EChangelistPromptMode::EditDescription)
	{
		return;
	}
	for (const FChangelistFile& File : Files)
	{
		const bool bExists = FileItems.ContainsByPredicate([&File](const FFileItemPtr& Item) { return Item->File.Filename == File.Filename; });
		if (!bExists)
		{
			TSharedRef<FFileItem> Item = MakeShared<FFileItem>();
			Item->File = File;
			Item->bChecked = bChecked;
			FileItems.Add(Item);
		}
	}
	RebuildTree();
	bDependenciesStale = bDependenciesChecked;
}

void SChangelistPrompt::RebuildTree()
{
	// Group by level when a level has two or more files (the level and its actors, or several actors).
	TMap<FString, int32> LevelCounts;
	for (const FFileItemPtr& Item : FileItems)
	{
		if (!Item->File.LevelPackageName.IsEmpty())
		{
			++LevelCounts.FindOrAdd(Item->File.LevelPackageName);
		}
	}

	RootItems.Reset();
	for (TPair<FString, FFileItemPtr>& Pair : GroupItems)
	{
		Pair.Value->Children.Reset();
	}

	TArray<FFileItemPtr> NewGroups;
	TSet<FString> UsedGroups;
	for (const FFileItemPtr& Item : FileItems)
	{
		const FString& Level = Item->File.LevelPackageName;
		Item->bInGroup = !Level.IsEmpty() && LevelCounts.FindRef(Level) >= 2;
		if (!Item->bInGroup)
		{
			RootItems.Add(Item);
			continue;
		}

		FFileItemPtr& Group = GroupItems.FindOrAdd(Level);
		if (!Group.IsValid())
		{
			Group = MakeShared<FFileItem>();
			Group->bIsGroup = true;
			Group->File.LevelPackageName = Level;
			Group->GroupLabel = Item->File.GetLevelName();
			NewGroups.Add(Group);
		}
		if (!UsedGroups.Contains(Level))
		{
			UsedGroups.Add(Level);
			RootItems.Add(Group);
		}
		Group->Children.Add(Item);
	}

	for (const FString& Level : UsedGroups)
	{
		// The level file itself first, then its actors by name.
		GroupItems[Level]->Children.StableSort([](const FFileItemPtr& A, const FFileItemPtr& B)
		{
			if (A->File.bIsExternalActor != B->File.bIsExternalActor)
			{
				return !A->File.bIsExternalActor;
			}
			return A->File.GetFriendlyName() < B->File.GetFriendlyName();
		});
	}

	if (FileTree.IsValid())
	{
		for (const FFileItemPtr& Group : NewGroups)
		{
			FileTree->SetItemExpansion(Group, Group->Children.Num() <= ChangelistPromptPrivate::MaxExpandedGroupSize);
		}
		FileTree->RequestTreeRefresh();
	}
}

void SChangelistPrompt::GetFileChildren(FFileItemPtr Item, TArray<FFileItemPtr>& OutChildren)
{
	if (Item.IsValid())
	{
		OutChildren = Item->Children;
	}
}

void SChangelistPrompt::SetChangelists(const TArray<FPendingChangelistInfo>& Changelists)
{
	const FString SelectedName = SelectedChangelist.IsValid() ? SelectedChangelist->Name : FString();

	AllChangelists = Changelists;
	ChangelistOptions.Reset();
	SelectedChangelist.Reset();
	for (const FPendingChangelistInfo& Info : Changelists)
	{
		if (!Info.bIsDefault)
		{
			ChangelistOptions.Add(MakeShared<FPendingChangelistInfo>(Info));
		}
	}
	for (const FChangelistPtr& Option : ChangelistOptions)
	{
		if (Option->Name == SelectedName)
		{
			SelectedChangelist = Option;
		}
	}
	if (!SelectedChangelist.IsValid() && ChangelistOptions.Num() > 0)
	{
		SelectedChangelist = ChangelistOptions[0];
	}

	if (ChangelistCombo.IsValid())
	{
		ChangelistCombo->RefreshOptions();
		ChangelistCombo->SetSelectedItem(SelectedChangelist);
	}
	if (Target == ETarget::Existing && !SelectedChangelist.IsValid() && Mode != EChangelistPromptMode::EditDescription)
	{
		Target = ETarget::New;
	}
}

void SChangelistPrompt::Dismiss()
{
	if (!bFinished)
	{
		Finish(FChangelistPromptResult(), true);
	}
}

FReply SChangelistPrompt::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Enter && InKeyEvent.IsControlDown())
	{
		if (CanConfirm())
		{
			return OnConfirm();
		}
		return FReply::Handled();
	}
	if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		return OnLeave();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

TSharedRef<ITableRow> SChangelistPrompt::GenerateFileRow(FFileItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedRef<STableRow<FFileItemPtr>> Row = SNew(STableRow<FFileItemPtr>, OwnerTable);

	if (Item->bIsGroup)
	{
		Row->SetContent(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SExpanderArrow, Row)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.f, 0.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([Item]()
				{
					int32 Checked = 0;
					for (const FFileItemPtr& Child : Item->Children)
					{
						Checked += Child->bChecked ? 1 : 0;
					}
					return Checked == 0 ? ECheckBoxState::Unchecked
						: Checked == Item->Children.Num() ? ECheckBoxState::Checked
						: ECheckBoxState::Undetermined;
				})
				.OnCheckStateChanged_Lambda([Item](ECheckBoxState State)
				{
					for (const FFileItemPtr& Child : Item->Children)
					{
						Child->bChecked = State == ECheckBoxState::Checked;
					}
				})
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f)
			[
				SNew(STextBlock)
				.Text_Lambda([Item]() { return FText::Format(LOCTEXT("LevelGroup", "{0}  ({1} {1}|plural(one=file,other=files))"), FText::FromString(Item->GroupLabel), FText::AsNumber(Item->Children.Num())); })
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.ToolTipText(FText::Format(LOCTEXT("LevelGroupTooltip", "The level {0} and its World Partition actors (one file per actor)."), FText::FromString(Item->File.LevelPackageName)))
			]);
		return Row;
	}

	Row->SetContent(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SExpanderArrow, Row)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.f, 0.f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([Item]() { return Item->bChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Item](ECheckBoxState State) { Item->bChecked = State == ECheckBoxState::Checked; })
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(46.f)
			[
				SNew(STextBlock)
				.Text(ChangeDescriptionGenerator::GetKindText(Item->File.Kind))
				.ColorAndOpacity(ChangeDescriptionGenerator::GetKindColor(Item->File.Kind))
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			// Inside a level group, the level name is already in the header.
			// Inside a level group the level is already in the header: "58E3PLY8JFYHUCC81NRKQ2 (BP_Door_12)".
			.Text_Lambda([Item]() { return FText::FromString(Item->bInGroup ? Item->File.GetListName(false) : Item->File.DisplayName); })
			.ToolTipText(FText::FromString(Item->File.PackageName.IsEmpty() ? Item->File.Filename : Item->File.PackageName + TEXT("\n") + Item->File.Filename))
		]);
	return Row;
}

TSharedRef<SWidget> SChangelistPrompt::MakeTargetRadio(ETarget InTarget, const FText& Label, TSharedRef<SWidget> Extra)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SCheckBox)
			.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
			.IsChecked_Lambda([this, InTarget]() { return Target == InTarget ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, InTarget](ECheckBoxState) { Target = InTarget; })
			.IsEnabled_Lambda([this, InTarget]() { return InTarget != ETarget::Existing || ChangelistOptions.Num() > 0; })
			[
				SNew(STextBlock)
				.Text(Label)
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		.Padding(8.f, 0.f, 0.f, 0.f)
		[
			Extra
		];
}

TSharedRef<SWidget> SChangelistPrompt::MakeChangelistCombo()
{
	return SAssignNew(ChangelistCombo, SComboBox<FChangelistPtr>)
		.OptionsSource(&ChangelistOptions)
		.InitiallySelectedItem(SelectedChangelist)
		.OnGenerateWidget(this, &SChangelistPrompt::GenerateChangelistItem)
		.OnSelectionChanged(this, &SChangelistPrompt::HandleChangelistSelected)
		.IsEnabled_Lambda([this]() { return ChangelistOptions.Num() > 0; })
		[
			SNew(STextBlock)
			.Text(this, &SChangelistPrompt::GetSelectedChangelistText)
		];
}

void SChangelistPrompt::HandleChangelistSelected(FChangelistPtr Item, ESelectInfo::Type SelectInfo)
{
	SelectedChangelist = Item;
	if (!Item.IsValid())
	{
		return;
	}

	if (Mode == EChangelistPromptMode::EditDescription)
	{
		// Replace: load the picked changelist's description, but don't throw away edits when the list is merely refreshed.
		// Add to: what is written stays, and goes to whichever changelist is picked.
		if (Item->Name != LoadedChangelistName && DescriptionEditor.IsValid())
		{
			LoadedChangelistName = Item->Name;
			if (EditMode == EEditMode::Replace)
			{
				DescriptionEditor->SetDescription(Item->Description);
			}
		}
		if (DescriptionEditor.IsValid())
		{
			DescriptionEditor->SetCheckPrefix(EditMode == EEditMode::AddTo ? Item->Description : FString());
		}
	}
	else if (SelectInfo != ESelectInfo::Direct)
	{
		Target = ETarget::Existing;
	}
}

TSharedRef<SWidget> SChangelistPrompt::GenerateChangelistItem(FChangelistPtr Item)
{
	const FText Label = Item.IsValid() ? FText::FromString(Item->GetLabel()) : FText::GetEmpty();
	FText Tooltip = FText::GetEmpty();
	if (Item.IsValid())
	{
		Tooltip = FText::Format(LOCTEXT("ChangelistTooltip", "{0}\n\n{1} file(s)"), FText::FromString(Item->Description), FText::AsNumber(Item->Files.Num()));
	}
	return SNew(STextBlock)
		.Text(Label)
		.ToolTipText(Tooltip);
}

FText SChangelistPrompt::GetSelectedChangelistText() const
{
	if (SelectedChangelist.IsValid())
	{
		return FText::FromString(SelectedChangelist->GetLabel());
	}
	return LOCTEXT("NoChangelistsHint", "(no other pending changelist)");
}

FText SChangelistPrompt::GetSuggestionText() const
{
	if (Mode != EChangelistPromptMode::SortFiles || Target != ETarget::Existing || PreferredReason.IsEmpty()
		|| !SelectedChangelist.IsValid() || SelectedChangelist->Name != PreferredName)
	{
		return FText::GetEmpty();
	}
	return FText::Format(LOCTEXT("SuggestedBecause", "Suggested: this changelist {0}."), FText::FromString(PreferredReason));
}

TArray<FChangelistFile> SChangelistPrompt::GetCheckedFiles() const
{
	TArray<FChangelistFile> Files;
	for (const FFileItemPtr& Item : FileItems)
	{
		if (Item->bChecked)
		{
			Files.Add(Item->File);
		}
	}
	return Files;
}

TArray<FChangelistFile> SChangelistPrompt::GetAllFiles() const
{
	TArray<FChangelistFile> Files;
	for (const FFileItemPtr& Item : FileItems)
	{
		Files.Add(Item->File);
	}
	return Files;
}

FText SChangelistPrompt::GetHeaderText() const
{
	switch (Mode)
	{
	case EChangelistPromptMode::NewChangelist:
		return LOCTEXT("NewHeader", "Create a new changelist");
	case EChangelistPromptMode::EditDescription:
		return LOCTEXT("EditHeader", "Edit a changelist description");
	default:
		return FText::Format(LOCTEXT("SortHeader", "{0} {0}|plural(one=file was,other=files were) placed in the default changelist. Which changelist {0}|plural(one=does it,other=do they) belong to?"),
			FText::AsNumber(FileItems.Num()));
	}
}

FText SChangelistPrompt::GetConfirmText() const
{
	if (Mode == EChangelistPromptMode::EditDescription)
	{
		return EditMode == EEditMode::AddTo ? LOCTEXT("AddToDescription", "Add to Description") : LOCTEXT("SaveDescription", "Save Description");
	}
	FText Text;
	switch (Target)
	{
	case ETarget::Existing:
		Text = SelectedChangelist.IsValid()
			? FText::Format(LOCTEXT("MoveToExisting", "Move to {0}"), FText::FromString(SelectedChangelist->Name))
			: LOCTEXT("Move", "Move");
		break;
	case ETarget::Leave:
		return LOCTEXT("Leave", "Leave in Default");
	default:
		Text = GetCheckedFiles().Num() > 0 ? LOCTEXT("CreateAndMove", "Create and Move") : LOCTEXT("Create", "Create");
		break;
	}
	const int32 Dependencies = GetCheckedDependencies().Num();
	return Dependencies > 0 ? FText::Format(LOCTEXT("ConfirmWithDependencies", "{0} (+{1} needed)"), Text, FText::AsNumber(Dependencies)) : Text;
}

bool SChangelistPrompt::CanConfirm() const
{
	const bool bHasDescription = DescriptionEditor.IsValid() && !DescriptionEditor->GetDescription().TrimStartAndEnd().IsEmpty();
	if (Mode == EChangelistPromptMode::EditDescription)
	{
		return SelectedChangelist.IsValid() && bHasDescription;
	}

	const bool bSorting = Mode == EChangelistPromptMode::SortFiles;
	switch (Target)
	{
	case ETarget::Existing:
		return SelectedChangelist.IsValid() && GetCheckedFiles().Num() > 0;
	case ETarget::Leave:
		return bSorting;
	default:
		return bHasDescription && (!bSorting || GetCheckedFiles().Num() > 0);
	}
}

FReply SChangelistPrompt::OnConfirm()
{
	if (Target == ETarget::Leave && Mode != EChangelistPromptMode::EditDescription)
	{
		return OnLeave();
	}

	ErrorText = FText::GetEmpty();
	FChangelistPromptResult Result;
	FText Error;

	if (Mode == EChangelistPromptMode::EditDescription)
	{
		const FString Written = DescriptionEditor->GetDescription().TrimStartAndEnd();
		if (!SelectedChangelist.IsValid() || Written.IsEmpty())
		{
			ErrorText = EditMode == EEditMode::AddTo
				? LOCTEXT("EditNeedsAddition", "Pick a changelist and write what to add.")
				: LOCTEXT("EditNeedsDescription", "Pick a changelist and write a description.");
			return FReply::Handled();
		}
		const FString Description = EditMode == EEditMode::AddTo ? AppendDescription(SelectedChangelist->Description, Written) : Written;
		if (!ChangeDescriptionGenerator::EditDescription(SelectedChangelist->Changelist, Description, Error))
		{
			ErrorText = Error;
			return FReply::Handled();
		}
		FChangeDescriptionGeneratorModule::Get().GetSuggestions().AddRecentDescription(Description);
		Result.bEdited = true;
		Result.Target = SelectedChangelist->Changelist;
		Result.TargetName = SelectedChangelist->Name;
		Result.TargetDescription = Description;
		Finish(Result, true);
		return FReply::Handled();
	}

	TArray<FString> Filenames;
	for (const FChangelistFile& File : GetCheckedFiles())
	{
		Filenames.Add(File.Filename);
	}

	if (Target == ETarget::Existing)
	{
		if (!SelectedChangelist.IsValid())
		{
			ErrorText = LOCTEXT("NoSelection", "Pick a changelist first.");
			return FReply::Handled();
		}
		if (!ChangeDescriptionGenerator::MoveFiles(SelectedChangelist->Changelist, Filenames, Error))
		{
			ErrorText = Error;
			return FReply::Handled();
		}
		Result.Target = SelectedChangelist->Changelist;
		Result.TargetName = SelectedChangelist->Name;
		Result.TargetDescription = SelectedChangelist->Description;
	}
	else
	{
		const FString Description = DescriptionEditor->GetDescription().TrimStartAndEnd();
		if (Description.IsEmpty())
		{
			ErrorText = LOCTEXT("NoDescription", "A new changelist needs a description.");
			return FReply::Handled();
		}
		const FSourceControlChangelistPtr Created = ChangeDescriptionGenerator::CreateChangelist(Description, Filenames, Error);
		if (!Created.IsValid())
		{
			ErrorText = Error;
			return FReply::Handled();
		}
		FChangeDescriptionGeneratorModule::Get().GetSuggestions().AddRecentDescription(Description);
		Result.Target = Created;
		Result.TargetName = ChangeDescriptionGenerator::GetChangelistName(Created);
		Result.TargetDescription = Description;
	}

	// The referenced files checked in the dependency preview go along.
	const TArray<FMissingDependency> Dependencies = GetCheckedDependencies();
	if (Dependencies.Num() > 0 && Result.Target.IsValid())
	{
		FText DependencyError;
		const bool bPulled = ChangeDescriptionGenerator::PullDependencies(Result.Target, Dependencies, DependencyError);
		FNotificationInfo Info(bPulled
			? FText::Format(LOCTEXT("DependenciesMovedAlong", "{0} referenced {0}|plural(one=file,other=files) added to changelist {1}"), FText::AsNumber(Dependencies.Num()), FText::FromString(Result.TargetName))
			: FText::Format(LOCTEXT("DependenciesNotMoved", "The files were moved, but the referenced files could not be: {0}"), DependencyError));
		Info.ExpireDuration = bPulled ? 4.f : 8.f;
		if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Notification->SetCompletionState(bPulled ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		}
	}

	Result.bMoved = true;
	Result.bSticky = bSticky && Mode == EChangelistPromptMode::SortFiles;
	Finish(Result, true);
	return FReply::Handled();
}

FReply SChangelistPrompt::OnLeave()
{
	Finish(FChangelistPromptResult(), true);
	return FReply::Handled();
}

void SChangelistPrompt::Finish(const FChangelistPromptResult& Result, bool bCloseWindow)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	OnFinished.ExecuteIfBound(Result);

	if (bCloseWindow)
	{
		if (TSharedPtr<SWindow> PinnedWindow = Window.Pin())
		{
			PinnedWindow->RequestDestroyWindow();
		}
	}
}

void SChangelistPrompt::SetEditMode(EEditMode NewMode)
{
	if (EditMode == NewMode || !DescriptionEditor.IsValid())
	{
		EditMode = NewMode;
		return;
	}
	EditMode = NewMode;

	const FString Current = GetSelectedDescription();
	const FString Written = DescriptionEditor->GetDescription();
	if (NewMode == EEditMode::Replace)
	{
		// Load the whole description, with what was written so far already appended.
		DescriptionEditor->SetDescription(AppendDescription(Current, Written));
		DescriptionEditor->SetCheckPrefix(FString());
	}
	else
	{
		// Back to adding: keep only what comes after the current description, if it is still there.
		const FString TrimmedCurrent = Current.TrimEnd();
		const FString Addition = !TrimmedCurrent.IsEmpty() && Written.StartsWith(TrimmedCurrent)
			? Written.RightChop(TrimmedCurrent.Len()).TrimStartAndEnd()
			: (TrimmedCurrent.IsEmpty() ? Written : FString());
		DescriptionEditor->SetDescription(Addition);
		DescriptionEditor->SetCheckPrefix(Current);
	}
	DescriptionEditor->FocusTextBox();
}

FString SChangelistPrompt::AppendDescription(const FString& Current, const FString& Added)
{
	const FString Base = Current.TrimEnd();
	const FString Addition = Added.TrimStartAndEnd();
	if (Addition.IsEmpty())
	{
		return Base;
	}
	return Base.IsEmpty() ? Addition : Base + TEXT("\n") + Addition;
}

FString SChangelistPrompt::GetSelectedDescription() const
{
	return SelectedChangelist.IsValid() ? SelectedChangelist->Description : FString();
}

EActiveTimerReturnType SChangelistPrompt::HandleDependencyTimer(double CurrentTime, float DeltaTime)
{
	CheckDependencies();
	return EActiveTimerReturnType::Stop;
}

void SChangelistPrompt::CheckDependencies()
{
	TArray<FChangelistFile> Files = GetCheckedFiles();
	// Into an existing changelist: what is already there is fine. Into a new one: only the moved files count.
	const FString TargetName = Mode == EChangelistPromptMode::SortFiles && Target == ETarget::Existing && SelectedChangelist.IsValid()
		? SelectedChangelist->Name
		: FString();

	TArray<FMissingDependency> Found;
	if (Files.Num() > 0)
	{
		Found = ChangeDescriptionGenerator::FindMissingDependencies(Files, TargetName, AllChangelists, true,
			GetDefault<UChangeDescriptionGeneratorSettings>()->bIncludeSoftReferences);
	}

	DependencyItems.Reset();
	for (const FMissingDependency& Dependency : Found)
	{
		TSharedRef<FDependencyItem> Item = MakeShared<FDependencyItem>();
		Item->Dependency = Dependency;
		Item->bChecked = Dependency.bRequired;
		DependencyItems.Add(Item);
	}
	bDependenciesChecked = true;
	bDependenciesStale = false;
	if (DependencyList.IsValid())
	{
		DependencyList->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SChangelistPrompt::GenerateDependencyRow(FDependencyItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	const FMissingDependency& Dependency = Item->Dependency;
	FString ReferencedBy = Dependency.ReferencedBy.IsEmpty() ? FString() : FString::Printf(TEXT("referenced by %s"), *Dependency.ReferencedBy);
	if (Dependency.bSoftReference)
	{
		ReferencedBy += TEXT(" (soft reference)");
	}
	const FLinearColor LocationColor = Dependency.Problem == EDependencyProblem::NotInSourceControl
		? FLinearColor(0.95f, 0.55f, 0.30f)
		: Dependency.bRequired ? FLinearColor(1.f, 0.78f, 0.3f) : FLinearColor(0.6f, 0.6f, 0.6f);

	return SNew(STableRow<FDependencyItemPtr>, OwnerTable)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.f, 0.f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([Item]() { return Item->bChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Item](ECheckBoxState State) { Item->bChecked = State == ECheckBoxState::Checked; })
		]
		+ SHorizontalBox::Slot()
		.FillWidth(0.5f)
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Dependency.File.GetListName(true)))
			.ToolTipText(FText::FromString(ReferencedBy + TEXT("\n") + Dependency.File.PackageName + TEXT("\n") + Dependency.File.Filename))
		]
		+ SHorizontalBox::Slot()
		.FillWidth(0.5f)
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f)
		[
			SNew(STextBlock)
			.Text(Dependency.GetLocationText())
			.ColorAndOpacity(LocationColor)
		]
	];
}

int32 SChangelistPrompt::GetRequiredDependencyCount() const
{
	int32 Required = 0;
	for (const FDependencyItemPtr& Item : DependencyItems)
	{
		Required += Item->Dependency.bRequired ? 1 : 0;
	}
	return Required;
}

FText SChangelistPrompt::GetDependencyHeaderText() const
{
	if (!bDependenciesChecked)
	{
		return GetDefault<UChangeDescriptionGeneratorSettings>()->bCheckDependenciesAfterMove
			? LOCTEXT("DependenciesChecking", "Checking what these files reference...")
			: LOCTEXT("DependenciesNotChecked", "Check whether these files reference assets that wouldn't be submitted with them.");
	}
	if (bDependenciesStale)
	{
		return LOCTEXT("DependenciesStale", "Files were added since the last check: check again.");
	}
	const int32 Required = GetRequiredDependencyCount();
	if (DependencyItems.Num() == 0)
	{
		return LOCTEXT("DependenciesAllGood", "Everything the checked files reference is in source control or moving with them.");
	}
	if (Required == 0)
	{
		return LOCTEXT("DependenciesOptional", "These referenced files have changes elsewhere. Check any to move them along:");
	}
	return FText::Format(LOCTEXT("DependenciesNeeded", "The checked files reference {0} {0}|plural(one=file,other=files) that wouldn't be submitted with them, so submitting would fail. Checked ones move along:"),
		FText::AsNumber(Required));
}

FSlateColor SChangelistPrompt::GetDependencyHeaderColor() const
{
	return bDependenciesChecked && !bDependenciesStale && GetRequiredDependencyCount() > 0
		? FSlateColor(FLinearColor(1.f, 0.72f, 0.2f))
		: FSlateColor::UseSubduedForeground();
}

TArray<FMissingDependency> SChangelistPrompt::GetCheckedDependencies() const
{
	TArray<FMissingDependency> Checked;
	for (const FDependencyItemPtr& Item : DependencyItems)
	{
		if (Item->bChecked)
		{
			Checked.Add(Item->Dependency);
		}
	}
	return Checked;
}

void SChangelistPrompt::SetAllChecked(bool bChecked)
{
	for (const FFileItemPtr& Item : FileItems)
	{
		Item->bChecked = bChecked;
	}
}

#undef LOCTEXT_NAMESPACE
