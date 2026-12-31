#include "SChangelistDependencies.h"

#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

void SChangelistDependencies::Construct(const FArguments& InArgs)
{
	AllChangelists = InArgs._Changelists;
	OnPulled = InArgs._OnPulled;
	for (const FPendingChangelistInfo& Info : AllChangelists)
	{
		FChangelistPtr Option = MakeShared<FPendingChangelistInfo>(Info);
		ChangelistOptions.Add(Option);
		if (Info.Name == InArgs._TargetChangelist)
		{
			Target = Option;
		}
	}
	if (!Target.IsValid() && ChangelistOptions.Num() > 0)
	{
		Target = ChangelistOptions[0];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(12.f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("DependenciesChangelist", "Changelist:"))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SComboBox<FChangelistPtr>)
					.OptionsSource(&ChangelistOptions)
					.InitiallySelectedItem(Target)
					.OnGenerateWidget(this, &SChangelistDependencies::GenerateChangelistItem)
					.OnSelectionChanged_Lambda([this](FChangelistPtr Item, ESelectInfo::Type SelectInfo)
					{
						if (Item.IsValid() && Item != Target)
						{
							Target = Item;
							Check();
						}
					})
					[
						SNew(STextBlock)
						.Text_Lambda([this]() { return Target.IsValid() ? FText::FromString(Target->GetLabel()) : FText::GetEmpty(); })
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(STextBlock)
				.Text(this, &SChangelistDependencies::GetHeaderText)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.AutoWrapText(true)
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
				.Padding(2.f)
				[
					SAssignNew(List, SListView<FItemPtr>)
					.ListItemsSource(&Items)
					.OnGenerateRow(this, &SChangelistDependencies::GenerateRow)
					.SelectionMode(ESelectionMode::None)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return ErrorText; })
				.ColorAndOpacity(FLinearColor(0.95f, 0.35f, 0.30f))
				.AutoWrapText(true)
				.Visibility_Lambda([this]() { return ErrorText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 10.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.Text(LOCTEXT("CheckAgain", "Check Again"))
					.ToolTipText(LOCTEXT("CheckAgainTooltip", "Ask source control again, e.g. after adding files elsewhere."))
					.OnClicked_Lambda([this]() { Check(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f)
				[
					SNew(SButton)
					.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
					.Text(this, &SChangelistDependencies::GetPullText)
					.IsEnabled_Lambda([this]() { return Target.IsValid() && GetCheckedCount() > 0; })
					.OnClicked(this, &SChangelistDependencies::OnPull)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.Text(LOCTEXT("CloseDependencies", "Close"))
					.OnClicked_Lambda([this]() { Close(); return FReply::Handled(); })
				]
			]
		]
	];

	if (InArgs._HasDependencies)
	{
		bChecked = true;
		SetDependencies(InArgs._Dependencies);
	}
	else
	{
		Check();
	}
}

TSharedRef<SChangelistDependencies> SChangelistDependencies::OpenWindow(const FArguments& InArgs)
{
	TSharedRef<SChangelistDependencies> Widget = SArgumentNew(InArgs, SChangelistDependencies);
	TSharedRef<SWindow> NewWindow = SNew(SWindow)
		.Title(LOCTEXT("DependenciesTitle", "Missing Dependencies"))
		.ClientSize(FVector2D(760.f, 480.f))
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		.SizingRule(ESizingRule::UserSized)
		[
			Widget
		];
	Widget->Window = NewWindow;

	const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (RootWindow.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(NewWindow, RootWindow.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(NewWindow);
	}
	return Widget;
}

FReply SChangelistDependencies::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		Close();
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void SChangelistDependencies::Check()
{
	ErrorText = FText::GetEmpty();
	if (!Target.IsValid())
	{
		SetDependencies({});
		return;
	}
	bChecked = true;
	SetDependencies(ChangeDescriptionGenerator::FindMissingDependencies(Target->Files, Target->Name, AllChangelists, true,
		GetDefault<UChangeDescriptionGeneratorSettings>()->bIncludeSoftReferences));
}

void SChangelistDependencies::SetDependencies(const TArray<FMissingDependency>& Dependencies)
{
	Items.Reset();
	for (const FMissingDependency& Dependency : Dependencies)
	{
		TSharedRef<FItem> Item = MakeShared<FItem>();
		Item->Dependency = Dependency;
		Item->bChecked = Dependency.bRequired;
		Items.Add(Item);
	}
	if (List.IsValid())
	{
		List->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SChangelistDependencies::GenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	const FMissingDependency& Dependency = Item->Dependency;
	const FLinearColor LocationColor = Dependency.Problem == EDependencyProblem::NotInSourceControl
		? FLinearColor(0.95f, 0.55f, 0.30f)
		: Dependency.bRequired ? FLinearColor(1.f, 0.78f, 0.3f) : FLinearColor(0.6f, 0.6f, 0.6f);

	FString ReferencedBy = Dependency.ReferencedBy.IsEmpty() ? FString() : FString::Printf(TEXT("referenced by %s"), *Dependency.ReferencedBy);
	if (Dependency.bSoftReference)
	{
		ReferencedBy += TEXT(" (soft reference)");
	}
	if (!Dependency.bRequired && !Dependency.bSoftReference)
	{
		ReferencedBy += TEXT(" (optional: the depot has a version)");
	}

	return SNew(STableRow<FItemPtr>, OwnerTable)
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
		.FillWidth(0.45f)
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(FText::FromString(Dependency.File.GetListName(true)))
				.ToolTipText(FText::FromString(Dependency.File.PackageName + TEXT("\n") + Dependency.File.Filename))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(FText::FromString(ReferencedBy))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(0.55f)
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f)
		[
			SNew(STextBlock)
			.Text(Dependency.GetLocationText())
			.ColorAndOpacity(LocationColor)
			.AutoWrapText(true)
		]
	];
}

TSharedRef<SWidget> SChangelistDependencies::GenerateChangelistItem(FChangelistPtr Item)
{
	return SNew(STextBlock).Text(Item.IsValid() ? FText::FromString(Item->GetLabel()) : FText::GetEmpty());
}

FText SChangelistDependencies::GetHeaderText() const
{
	if (!Target.IsValid())
	{
		return LOCTEXT("DependenciesNoChangelist", "There is no pending changelist.");
	}
	if (!bChecked)
	{
		return LOCTEXT("DependenciesWindowChecking", "Checking...");
	}
	int32 Required = 0;
	for (const FItemPtr& Item : Items)
	{
		Required += Item->Dependency.bRequired ? 1 : 0;
	}
	if (Items.Num() == 0)
	{
		return FText::Format(LOCTEXT("DependenciesNone", "Everything changelist {0} references is in source control or in the changelist."), FText::FromString(Target->Name));
	}
	if (Required == 0)
	{
		return FText::Format(LOCTEXT("DependenciesOptionalOnly", "Changelist {0} can be submitted as is. These referenced files have changes elsewhere, if you want them too:"), FText::FromString(Target->Name));
	}
	return FText::Format(LOCTEXT("DependenciesRequired", "Changelist {0} references {1} {1}|plural(one=file,other=files) that wouldn't be submitted with it. Submitting would fail validation, or leave broken references for everyone else:"),
		FText::FromString(Target->Name), FText::AsNumber(Required));
}

int32 SChangelistDependencies::GetCheckedCount() const
{
	int32 Count = 0;
	for (const FItemPtr& Item : Items)
	{
		Count += Item->bChecked ? 1 : 0;
	}
	return Count;
}

FText SChangelistDependencies::GetPullText() const
{
	return FText::Format(LOCTEXT("PullDependencies", "Add {0} to Changelist {1}"), FText::AsNumber(GetCheckedCount()),
		FText::FromString(Target.IsValid() ? Target->Name : FString()));
}

FReply SChangelistDependencies::OnPull()
{
	TArray<FMissingDependency> Checked;
	for (const FItemPtr& Item : Items)
	{
		if (Item->bChecked)
		{
			Checked.Add(Item->Dependency);
		}
	}

	FText Error;
	if (!Target.IsValid() || !ChangeDescriptionGenerator::PullDependencies(Target->Changelist, Checked, Error))
	{
		ErrorText = Error;
		return FReply::Handled();
	}

	FNotificationInfo Info(FText::Format(LOCTEXT("DependenciesPulled", "{0} {0}|plural(one=file,other=files) added to changelist {1}"),
		FText::AsNumber(Checked.Num()), FText::FromString(Target->Name)));
	Info.ExpireDuration = 4.f;
	if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Notification->SetCompletionState(SNotificationItem::CS_Success);
	}
	OnPulled.ExecuteIfBound();
	Close();
	return FReply::Handled();
}

void SChangelistDependencies::Close()
{
	if (TSharedPtr<SWindow> PinnedWindow = Window.Pin())
	{
		PinnedWindow->RequestDestroyWindow();
	}
}

#undef LOCTEXT_NAMESPACE
