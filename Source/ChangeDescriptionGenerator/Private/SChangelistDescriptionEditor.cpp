#include "SChangelistDescriptionEditor.h"

#include "AIActivity.h"
#include "BrowserTaskScanner.h"
#include "ChangeDescriptionGeneratorModule.h"
#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistAutoDescription.h"
#include "ChangelistRules.h"
#include "ChangelistSuggestions.h"
#include "JiraTaskSource.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

void SChangelistDescriptionEditor::Construct(const FArguments& InArgs)
{
	OnGetFiles = InArgs._OnGetFiles;
	OnTextChanged = InArgs._OnTextChanged;

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SBox)
			.MinDesiredHeight(110.f)
			[
				SAssignNew(TextBox, SMultiLineEditableTextBox)
				.Text(FText::FromString(InArgs._InitialText))
				.HintText(LOCTEXT("DescriptionHint", "Describe the change. The buttons below insert files, levels, tasks, departments..."))
				.AutoWrapText(true)
				.OnTextChanged_Lambda([this](const FText& NewText)
				{
					AutoStatus = FText::GetEmpty();
					UpdateWarnings();
					OnTextChanged.ExecuteIfBound();
				})
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return FText::Join(FText::FromString(TEXT("  ")), Warnings); })
			.ColorAndOpacity(FLinearColor(1.f, 0.72f, 0.2f))
			.AutoWrapText(true)
			.Visibility_Lambda([this]() { return Warnings.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
			.ToolTipText(LOCTEXT("WarningsTooltip", "Description checks from Project Settings > Plugins > Change Description Generator. They are only warnings."))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return AutoStatus; })
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
			.Visibility_Lambda([this]() { return AutoStatus.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SAssignNew(Buttons, SWrapBox)
			.UseAllottedSize(true)
		]
	];

	Warnings = ChangeDescriptionGenerator::CheckDescription(InArgs._InitialText);

	FChangeDescriptionGeneratorModule& Module = FChangeDescriptionGeneratorModule::Get();
	FChangelistSuggestions* Suggestions = &Module.GetSuggestions();
	TSharedRef<FBrowserTaskScanner> Scanner = Module.GetBrowserScanner();

	// Warm up the browser scan so the results are ready when the button is clicked (only once the user allowed it).
	Scanner->RequestScan();

	Buttons->AddSlot()
	.Padding(2.f)
	[
		SNew(SButton)
		.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
		.ToolTipText(LOCTEXT("AutoTooltip", "Draft a description of what matters most in this change: levels, Blueprints and code first, with the assets they use counted rather than listed. Adds the department, the task and the AI sessions when they are clear, and leaves them out otherwise. Your own text is kept. Click again to update the draft. Nothing leaves this machine."))
		.OnClicked(this, &SChangelistDescriptionEditor::HandleAutoClicked)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Star"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("Auto", "Auto"))
			]
		]
	];

	AddButton(LOCTEXT("ThisChange", "This Change"),
		LOCTEXT("ThisChangeTooltip", "A summary of the files in this changelist, the file list, or any one of the files."),
		"Icons.Edit",
		LOCTEXT("ThisChangeEmpty", "No files selected"),
		[this]() { return FChangelistSuggestions::GetFileSuggestions(OnGetFiles.IsBound() ? OnGetFiles.Execute() : TArray<FChangelistFile>()); });

	TSharedRef<FJiraTaskSource> Jira = Module.GetJiraSource();
	if (FJiraTaskSource::IsConfigured())
	{
		Jira->RequestRefresh();
	}

	TWeakPtr<FBrowserTaskScanner> WeakScanner = Scanner;
	TWeakPtr<FJiraTaskSource> WeakJira = Jira;
	AddButton(LOCTEXT("Tasks", "Tasks & Bugs"),
		LOCTEXT("TasksTooltip", "Your Jira issues, and the tasks and bugs open in your browser tabs or visited recently (Jira, Azure DevOps, GitHub, ShotGrid... see the tracker patterns in Project Settings)."),
		"Icons.Search",
		LOCTEXT("TasksEmpty", "No task or bug found"),
		[WeakScanner, WeakJira]()
		{
			TArray<FChangelistSuggestion> Result;
			if (TSharedPtr<FJiraTaskSource> PinnedJira = WeakJira.Pin())
			{
				Result.Append(PinnedJira->GetSuggestions());
			}
			if (TSharedPtr<FBrowserTaskScanner> PinnedScanner = WeakScanner.Pin())
			{
				Result.Append(PinnedScanner->GetSuggestions());
			}
			return Result;
		},
		[WeakScanner, WeakJira]()
		{
			if (TSharedPtr<FJiraTaskSource> PinnedJira = WeakJira.Pin())
			{
				if (FJiraTaskSource::IsConfigured())
				{
					PinnedJira->RequestRefresh();
				}
			}
			if (TSharedPtr<FBrowserTaskScanner> PinnedScanner = WeakScanner.Pin())
			{
				PinnedScanner->RequestScan();
			}
		},
		[WeakScanner, WeakJira](FMenuBuilder& MenuBuilder)
		{
			const FUIAction Disabled(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; }));

			TSharedPtr<FJiraTaskSource> PinnedJira = WeakJira.Pin();
			if (PinnedJira && FJiraTaskSource::IsConfigured())
			{
				MenuBuilder.BeginSection(NAME_None, LOCTEXT("JiraSection", "Jira"));
				MenuBuilder.AddMenuEntry(
					PinnedJira->IsLoading() ? LOCTEXT("JiraLoading", "Asking Jira... open this menu again in a moment") : FText::FromString(PinnedJira->GetStatus()),
					FText::FromString(PinnedJira->GetStatus()), FSlateIcon(), Disabled);
				MenuBuilder.AddMenuEntry(LOCTEXT("JiraRefresh", "Refresh Jira"),
					LOCTEXT("JiraRefreshTooltip", "Run the Jira query again."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
					FUIAction(
						FExecuteAction::CreateLambda([WeakJira]() { if (TSharedPtr<FJiraTaskSource> P = WeakJira.Pin()) { P->RequestRefresh(0.0); } }),
						FCanExecuteAction::CreateLambda([WeakJira]() { TSharedPtr<FJiraTaskSource> P = WeakJira.Pin(); return P && !P->IsLoading(); })));
				MenuBuilder.EndSection();
			}

			TSharedPtr<FBrowserTaskScanner> PinnedScanner = WeakScanner.Pin();
			if (!PinnedScanner)
			{
				return;
			}

			auto SetBrowserAccess = [WeakScanner](EChangeDescriptionGeneratorBrowserAccess Access)
			{
				UChangeDescriptionGeneratorSettings* Settings = GetMutableDefault<UChangeDescriptionGeneratorSettings>();
				Settings->BrowserAccess = Access;
				Settings->SaveConfig();
				if (TSharedPtr<FBrowserTaskScanner> P = WeakScanner.Pin())
				{
					P->RequestScan(0.0);
				}
			};

			// The project can turn the feature off for everyone: then there is nothing to ask or show.
			if (!GetDefault<UChangeDescriptionGeneratorProjectSettings>()->bAllowReadingBrowsers)
			{
				return;
			}

			MenuBuilder.BeginSection(NAME_None, LOCTEXT("BrowserSection", "Browsers"));
			switch (GetDefault<UChangeDescriptionGeneratorSettings>()->BrowserAccess)
			{
			case EChangeDescriptionGeneratorBrowserAccess::Ask:
				MenuBuilder.AddMenuEntry(
					LOCTEXT("BrowserAsk", "Also look for tasks in your browser tabs and history?"),
					LOCTEXT("BrowserAskTooltip", "Reads the open tabs and the last days of history of Chrome, Edge, Brave, Vivaldi, Opera, Chromium and Firefox on this machine. Only links matching a tracker pattern (Jira, GitHub issues...) are kept, and nothing leaves this machine. You can change this later in Editor Preferences > Plugins > Change Description Generator > Browser Access."),
					FSlateIcon(), Disabled);
				MenuBuilder.AddMenuEntry(LOCTEXT("BrowserAllow", "Allow"),
					LOCTEXT("BrowserAllowTooltip", "Read the browser tabs and history, now and next time."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([SetBrowserAccess]() { SetBrowserAccess(EChangeDescriptionGeneratorBrowserAccess::Allowed); })));
				MenuBuilder.AddMenuEntry(LOCTEXT("BrowserDeny", "Don't Allow"),
					LOCTEXT("BrowserDenyTooltip", "Never read the browsers, and don't ask again."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([SetBrowserAccess]() { SetBrowserAccess(EChangeDescriptionGeneratorBrowserAccess::Off); })));
				break;

			case EChangeDescriptionGeneratorBrowserAccess::Allowed:
				MenuBuilder.AddMenuEntry(
					PinnedScanner->IsScanning() ? LOCTEXT("Scanning", "Scanning browsers... open this menu again in a moment") : FText::FromString(PinnedScanner->GetStatus()),
					FText::FromString(PinnedScanner->GetStatus()), FSlateIcon(), Disabled);
				MenuBuilder.AddMenuEntry(LOCTEXT("Rescan", "Scan Again"),
					LOCTEXT("RescanTooltip", "Read the browser tabs and history again."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
					FUIAction(
						FExecuteAction::CreateLambda([WeakScanner]() { if (TSharedPtr<FBrowserTaskScanner> P = WeakScanner.Pin()) { P->RequestScan(0.0); } }),
						FCanExecuteAction::CreateLambda([WeakScanner]() { TSharedPtr<FBrowserTaskScanner> P = WeakScanner.Pin(); return P && !P->IsScanning(); })));
				break;

			default:
				MenuBuilder.AddMenuEntry(LOCTEXT("BrowserOff", "Reading browsers is off"), FText::GetEmpty(), FSlateIcon(), Disabled);
				MenuBuilder.AddMenuEntry(LOCTEXT("BrowserTurnOn", "Turn On"),
					LOCTEXT("BrowserTurnOnTooltip", "Read the open tabs and recent history of the browsers on this machine. Only links matching a tracker pattern are kept, and nothing leaves this machine."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([SetBrowserAccess]() { SetBrowserAccess(EChangeDescriptionGeneratorBrowserAccess::Allowed); })));
				break;
			}
			MenuBuilder.EndSection();
		});

	TSharedRef<FAIActivityScanner> AIScanner = Module.GetAIScanner();
	TSharedRef<FAIActivityLog> AILog = Module.GetAIActivityLog();
	AIScanner->RequestScan();
	TWeakPtr<FAIActivityScanner> WeakAIScanner = AIScanner;
	TWeakPtr<FAIActivityLog> WeakAILog = AILog;
	AddButton(LOCTEXT("AIChanges", "AI Changes"),
		LOCTEXT("AIChangesTooltip", "What AI tools did in this project: Claude Code and Codex sessions (prompt, files edited, assets touched through MCP), notes agents left, and AI sessions you marked from the Tools menu. Sessions that touched these files come first. Shift+click inserts a detailed block."),
		"Icons.Help",
		LOCTEXT("AIChangesEmpty", "No AI work found"),
		[this, WeakAIScanner, WeakAILog]()
		{
			TSharedPtr<FAIActivityScanner> PinnedScanner = WeakAIScanner.Pin();
			TSharedPtr<FAIActivityLog> PinnedLog = WeakAILog.Pin();
			if (!PinnedLog)
			{
				return TArray<FChangelistSuggestion>();
			}
			TArray<FAISession> Sessions = PinnedLog->GetManualSessions();
			Sessions.Append(AIActivity::ReadNotes(GetDefault<UChangeDescriptionGeneratorSettings>()->AIHistoryDays));
			if (PinnedScanner)
			{
				Sessions.Append(PinnedScanner->GetSessions());
			}
			return AIActivity::BuildSuggestions(OnGetFiles.IsBound() ? OnGetFiles.Execute() : TArray<FChangelistFile>(), Sessions, *PinnedLog);
		},
		[WeakAIScanner]() { if (TSharedPtr<FAIActivityScanner> P = WeakAIScanner.Pin()) { P->RequestScan(); } },
		[WeakAIScanner, WeakAILog](FMenuBuilder& MenuBuilder)
		{
			const FUIAction Disabled(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; }));
			TSharedPtr<FAIActivityScanner> PinnedScanner = WeakAIScanner.Pin();
			TSharedPtr<FAIActivityLog> PinnedLog = WeakAILog.Pin();
			if (!PinnedScanner || !PinnedLog)
			{
				return;
			}

			auto SetAIAccess = [WeakAIScanner](EChangeDescriptionGeneratorAIAccess Access)
			{
				UChangeDescriptionGeneratorSettings* Settings = GetMutableDefault<UChangeDescriptionGeneratorSettings>();
				Settings->AIAccess = Access;
				Settings->SaveConfig();
				if (TSharedPtr<FAIActivityScanner> P = WeakAIScanner.Pin())
				{
					P->RequestScan(0.0);
				}
			};

			MenuBuilder.BeginSection(NAME_None, LOCTEXT("AILogsSection", "AI session logs"));
			switch (GetDefault<UChangeDescriptionGeneratorSettings>()->AIAccess)
			{
			case EChangeDescriptionGeneratorAIAccess::Ask:
				MenuBuilder.AddMenuEntry(
					LOCTEXT("AIAsk", "Read your Claude Code and Codex session logs?"),
					LOCTEXT("AIAskTooltip", "Reads the session logs these tools keep on this machine (~/.claude/projects and ~/.codex/sessions) to list the sessions that worked on this project: what was asked, the files edited, and the assets touched through MCP tools. Nothing leaves this machine. You can change this later in Editor Preferences > Plugins > Change Description Generator > AI Access."),
					FSlateIcon(), Disabled);
				MenuBuilder.AddMenuEntry(LOCTEXT("AIAllow", "Allow"), LOCTEXT("AIAllowTooltip", "Read the AI session logs, now and next time."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([SetAIAccess]() { SetAIAccess(EChangeDescriptionGeneratorAIAccess::Allowed); })));
				MenuBuilder.AddMenuEntry(LOCTEXT("AIDeny", "Don't Allow"), LOCTEXT("AIDenyTooltip", "Never read them, and don't ask again. Notes and marked sessions still work."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([SetAIAccess]() { SetAIAccess(EChangeDescriptionGeneratorAIAccess::Off); })));
				break;
			case EChangeDescriptionGeneratorAIAccess::Allowed:
				MenuBuilder.AddMenuEntry(
					PinnedScanner->IsScanning() ? LOCTEXT("AIScanning", "Reading AI session logs... open this menu again in a moment") : FText::FromString(PinnedScanner->GetStatus()),
					FText::FromString(PinnedScanner->GetStatus()), FSlateIcon(), Disabled);
				MenuBuilder.AddMenuEntry(LOCTEXT("AIRescan", "Read Again"), LOCTEXT("AIRescanTooltip", "Read the AI session logs again."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
					FUIAction(
						FExecuteAction::CreateLambda([WeakAIScanner]() { if (TSharedPtr<FAIActivityScanner> P = WeakAIScanner.Pin()) { P->RequestScan(0.0); } }),
						FCanExecuteAction::CreateLambda([WeakAIScanner]() { TSharedPtr<FAIActivityScanner> P = WeakAIScanner.Pin(); return P && !P->IsScanning(); })));
				break;
			default:
				MenuBuilder.AddMenuEntry(LOCTEXT("AIOff", "Reading AI session logs is off"), FText::GetEmpty(), FSlateIcon(), Disabled);
				MenuBuilder.AddMenuEntry(LOCTEXT("AITurnOn", "Turn On"), LOCTEXT("AITurnOnTooltip", "Read the Claude Code and Codex session logs on this machine. Nothing leaves this machine."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([SetAIAccess]() { SetAIAccess(EChangeDescriptionGeneratorAIAccess::Allowed); })));
				break;
			}
			MenuBuilder.EndSection();

			// For tools whose work can't be read (ChatGPT, claude.ai...): mark the time spent with them.
			MenuBuilder.BeginSection(NAME_None, LOCTEXT("AIManualSection", "Other AI tools"));
			if (PinnedLog->IsManualSessionActive())
			{
				MenuBuilder.AddMenuEntry(
					FText::Format(LOCTEXT("AIEndSession", "End AI Session ({0})"), FText::FromString(PinnedLog->GetManualSessionLabel())),
					LOCTEXT("AIEndSessionTooltip", "Stop counting editor edits, saves and code changes as AI work."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([WeakAILog]() { if (TSharedPtr<FAIActivityLog> P = WeakAILog.Pin()) { P->EndManualSession(); } })));
			}
			else
			{
				MenuBuilder.AddSubMenu(
					LOCTEXT("AIStartSession", "Start AI Session"),
					LOCTEXT("AIStartSessionTooltip", "For AI tools whose work can't be read, like ChatGPT or claude.ai in a browser: from now until you end the session, editor edits, saves and code or config changes on disk are listed as that tool's work."),
					FNewMenuDelegate::CreateLambda([WeakAILog](FMenuBuilder& SubMenu)
					{
						for (const FString& Agent : AIActivity::GetManualSessionAgents())
						{
							SubMenu.AddMenuEntry(FText::FromString(Agent), FText::GetEmpty(), FSlateIcon(),
								FUIAction(FExecuteAction::CreateLambda([WeakAILog, Agent]() { if (TSharedPtr<FAIActivityLog> P = WeakAILog.Pin()) { P->StartManualSession(Agent); } })));
						}
					}));
			}
			MenuBuilder.EndSection();
		});

	AddButton(LOCTEXT("RecentFiles", "Recent Files"),
		LOCTEXT("RecentFilesTooltip", "Assets you saved recently."),
		"Icons.Save",
		LOCTEXT("RecentFilesEmpty", "Nothing saved yet"),
		[Suggestions]() { return Suggestions->GetRecentFiles(); });

	AddButton(LOCTEXT("RecentAssets", "Recent Assets"),
		LOCTEXT("RecentAssetsTooltip", "Assets you opened recently in an asset editor."),
		"Icons.FolderOpen",
		LOCTEXT("RecentAssetsEmpty", "No asset opened yet"),
		[Suggestions]() { return Suggestions->GetRecentAssets(); });

	AddButton(LOCTEXT("RecentLevels", "Recent Levels"),
		LOCTEXT("RecentLevelsTooltip", "The levels open now, and the levels you opened or saved recently."),
		"ClassIcon.World",
		LOCTEXT("RecentLevelsEmpty", "No level opened yet"),
		[Suggestions]() { return Suggestions->GetRecentLevels(); });

	AddButton(LOCTEXT("ShippingLevels", "Shipping Levels"),
		LOCTEXT("ShippingLevelsTooltip", "The levels listed in Project Settings > Change Description Generator, and the maps the project packages."),
		"Icons.Star",
		LOCTEXT("ShippingLevelsEmpty", "No shipping level set (Project Settings > Plugins > Change Description Generator)"),
		[Suggestions]() { return Suggestions->GetShippingLevels(); });

	TArray<FChangeDescriptionGeneratorCategory> Categories = GetDefault<UChangeDescriptionGeneratorProjectSettings>()->Categories;
	Categories.Append(GetDefault<UChangeDescriptionGeneratorSettings>()->PersonalCategories);
	for (const FChangeDescriptionGeneratorCategory& Category : Categories)
	{
		if (!Category.bEnabled || Category.Name.IsEmpty())
		{
			continue;
		}
		AddButton(FText::FromString(Category.Name),
			FText::Format(LOCTEXT("CategoryTooltip", "Insert a {0} entry. Edit the list in Project Settings (or Editor Preferences) > Plugins > Change Description Generator."), FText::FromString(Category.Name)),
			"Icons.Filter",
			LOCTEXT("CategoryEmpty", "The list is empty"),
			[Category]() { return FChangelistSuggestions::GetCategorySuggestions(Category); });
	}

	AddButton(LOCTEXT("RecentDescriptions", "Recent Descriptions"),
		LOCTEXT("RecentDescriptionsTooltip", "Descriptions of the changelists you created recently. Shift+click inserts the first line only."),
		"Icons.Clipboard",
		LOCTEXT("RecentDescriptionsEmpty", "No changelist created yet"),
		[Suggestions]() { return Suggestions->GetRecentDescriptions(); });
}

void SChangelistDescriptionEditor::AddButton(const FText& Label, const FText& Tooltip, FName Icon, const FText& EmptyText, FGetSuggestions GetSuggestions,
	TFunction<void()> OnOpening, FAddEntries AddExtraEntries)
{
	const int32 Index = ButtonInfos.Num();
	FButton& Button = ButtonInfos.AddDefaulted_GetRef();
	Button.GetSuggestions = MoveTemp(GetSuggestions);
	Button.OnOpening = MoveTemp(OnOpening);
	Button.AddExtraEntries = MoveTemp(AddExtraEntries);
	Button.EmptyText = EmptyText;

	Buttons->AddSlot()
	.Padding(2.f)
	[
		SNew(SComboButton)
		.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
		.ToolTipText(Tooltip)
		.HasDownArrow(true)
		.OnGetMenuContent(FOnGetContent::CreateSP(this, &SChangelistDescriptionEditor::BuildMenu, Index))
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush(Icon))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
			]
		]
	];
}

TSharedRef<SWidget> SChangelistDescriptionEditor::BuildMenu(int32 ButtonIndex)
{
	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.SetSearchable(true);

	if (!ButtonInfos.IsValidIndex(ButtonIndex))
	{
		return MenuBuilder.MakeWidget();
	}
	const FButton& Button = ButtonInfos[ButtonIndex];
	if (Button.OnOpening)
	{
		Button.OnOpening();
	}
	if (Button.AddExtraEntries)
	{
		Button.AddExtraEntries(MenuBuilder);
	}

	const TArray<FChangelistSuggestion> Suggestions = Button.GetSuggestions ? Button.GetSuggestions() : TArray<FChangelistSuggestion>();
	if (Suggestions.Num() == 0)
	{
		MenuBuilder.AddMenuEntry(Button.EmptyText, FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
		return MenuBuilder.MakeWidget();
	}

	bool bSectionOpen = false;
	FString CurrentSection;
	for (const FChangelistSuggestion& Suggestion : Suggestions)
	{
		if (!bSectionOpen || Suggestion.Section != CurrentSection)
		{
			if (bSectionOpen)
			{
				MenuBuilder.EndSection();
			}
			MenuBuilder.BeginSection(NAME_None, FText::FromString(Suggestion.Section));
			bSectionOpen = true;
			CurrentSection = Suggestion.Section;
		}

		FString Tooltip = Suggestion.Tooltip;
		if (!Suggestion.AltInsertText.IsEmpty() && Suggestion.AltInsertText != Suggestion.InsertText)
		{
			Tooltip += FString::Printf(TEXT("\n\nClick: insert \"%s\"\nShift+click: insert \"%s\""),
				*Suggestion.InsertText.TrimStartAndEnd(), *Suggestion.AltInsertText.TrimStartAndEnd());
		}

		MenuBuilder.AddMenuEntry(
			FText::FromString(Suggestion.Label),
			FText::FromString(Tooltip),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SChangelistDescriptionEditor::InsertSuggestion, Suggestion)));
	}
	if (bSectionOpen)
	{
		MenuBuilder.EndSection();
	}
	return MenuBuilder.MakeWidget();
}

void SChangelistDescriptionEditor::InsertSuggestion(FChangelistSuggestion Suggestion)
{
	const bool bLongForm = FSlateApplication::Get().GetModifierKeys().IsShiftDown() && !Suggestion.AltInsertText.IsEmpty();
	const FString& Text = bLongForm ? Suggestion.AltInsertText : Suggestion.InsertText;
	if (TextBox.IsValid() && !Text.IsEmpty())
	{
		TextBox->InsertTextAtCursor(FText::FromString(Text));
		FocusTextBox();
	}
}

FReply SChangelistDescriptionEditor::HandleAutoClicked()
{
	const TArray<FChangelistFile> Files = OnGetFiles.IsBound() ? OnGetFiles.Execute() : TArray<FChangelistFile>();
	const FString Written = GetDescription();
	// The previous draft is about to be replaced: what it says doesn't count as already written.
	const FString Own = ChangeDescriptionGenerator::RemoveDraft(Written, LastAutoDraft);
	const FString Draft = ChangeDescriptionGenerator::DraftDescription(
		ChangeDescriptionGenerator::GatherAutoInput(Files, CheckPrefix.IsEmpty() ? Own : CheckPrefix + TEXT("\n") + Own));
	if (Draft.IsEmpty() || !TextBox.IsValid())
	{
		AutoStatus = LOCTEXT("AutoNoFiles", "Auto: there are no files to describe.");
		return FReply::Handled();
	}

	const FString Current = Written.Replace(TEXT("\r\n"), TEXT("\n"));
	const FString Merged = ChangeDescriptionGenerator::MergeDraft(Written, LastAutoDraft, Draft);
	if (Merged.StartsWith(Current, ESearchCase::CaseSensitive))
	{
		// Typed at the end rather than set, so Ctrl+Z takes it back.
		if (Merged.Len() > Current.Len())
		{
			TextBox->GoTo(ETextLocation::EndOfDocument);
			TextBox->InsertTextAtCursor(FText::FromString(Merged.Mid(Current.Len())));
		}
	}
	else
	{
		TextBox->SetText(FText::FromString(Merged));
	}
	LastAutoDraft = Draft;
	UpdateWarnings();
	FocusTextBox();

	FChangeDescriptionGeneratorModule& Module = FChangeDescriptionGeneratorModule::Get();
	AutoStatus = Module.GetBrowserScanner()->IsScanning() || Module.GetJiraSource()->IsLoading() || Module.GetAIScanner()->IsScanning()
		? LOCTEXT("AutoStillLoading", "Tasks or AI sessions are still loading. Click Auto again in a moment to include them.")
		: FText::GetEmpty();
	return FReply::Handled();
}

void SChangelistDescriptionEditor::SetDescription(const FString& Description)
{
	if (TextBox.IsValid())
	{
		TextBox->SetText(FText::FromString(Description));
	}
	UpdateWarnings();
}

void SChangelistDescriptionEditor::SetCheckPrefix(const FString& Prefix)
{
	CheckPrefix = Prefix.TrimEnd();
	UpdateWarnings();
}

void SChangelistDescriptionEditor::UpdateWarnings()
{
	const FString Written = GetDescription();
	Warnings = ChangeDescriptionGenerator::CheckDescription(CheckPrefix.IsEmpty() ? Written : CheckPrefix + TEXT("\n") + Written);
}

FString SChangelistDescriptionEditor::GetDescription() const
{
	return TextBox.IsValid() ? TextBox->GetText().ToString() : FString();
}

void SChangelistDescriptionEditor::FocusTextBox()
{
	if (TextBox.IsValid())
	{
		FSlateApplication::Get().SetKeyboardFocus(TextBox, EFocusCause::SetDirectly);
	}
}

#undef LOCTEXT_NAMESPACE
