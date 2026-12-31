#include "ChangeDescriptionGeneratorModule.h"

#include "AIActivity.h"
#include "BrowserTaskScanner.h"
#include "ChangelistOperations.h"
#include "ChangelistSubmitCheck.h"
#include "ChangelistSuggestions.h"
#include "ChangelistWatcher.h"
#include "JiraTaskSource.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

FChangeDescriptionGeneratorModule::FChangeDescriptionGeneratorModule() = default;
FChangeDescriptionGeneratorModule::~FChangeDescriptionGeneratorModule() = default;

FChangeDescriptionGeneratorModule& FChangeDescriptionGeneratorModule::Get()
{
	return FModuleManager::LoadModuleChecked<FChangeDescriptionGeneratorModule>("ChangeDescriptionGenerator");
}

bool FChangeDescriptionGeneratorModule::IsAvailable()
{
	return FModuleManager::Get().IsModuleLoaded("ChangeDescriptionGenerator");
}

void FChangeDescriptionGeneratorModule::StartupModule()
{
	Suggestions = MakeUnique<FChangelistSuggestions>();
	BrowserScanner = MakeShared<FBrowserTaskScanner>();
	JiraSource = MakeShared<FJiraTaskSource>();
	AIScanner = MakeShared<FAIActivityScanner>();
	AIActivityLog = MakeShared<FAIActivityLog>();
	AIActivityLog->Initialize();

	// No prompts in commandlets, automation or build machines.
	if (!IsRunningCommandlet() && !FApp::IsUnattended())
	{
		Watcher = MakeShared<FChangelistWatcher>();
		Watcher->Initialize();
	}

	// Does nothing unless the project turns the description checks on.
	SubmitCheck = MakeShared<FChangelistSubmitCheck>();
	SubmitCheck->Initialize();

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FChangeDescriptionGeneratorModule::RegisterMenus));
}

void FChangeDescriptionGeneratorModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	if (SubmitCheck)
	{
		SubmitCheck->Shutdown();
		SubmitCheck.Reset();
	}
	if (Watcher)
	{
		Watcher->Shutdown();
		Watcher.Reset();
	}
	JiraSource.Reset();
	if (AIActivityLog)
	{
		AIActivityLog->Shutdown();
		AIActivityLog.Reset();
	}
	AIScanner.Reset();
	BrowserScanner.Reset();
	Suggestions.Reset();
}

void FChangeDescriptionGeneratorModule::OpenNewChangelistWindow()
{
	if (Watcher)
	{
		Watcher->OpenNewChangelistWindow();
	}
}

void FChangeDescriptionGeneratorModule::OpenSortDefaultChangelistWindow()
{
	if (Watcher)
	{
		Watcher->OpenSortDefaultChangelistWindow();
	}
}

void FChangeDescriptionGeneratorModule::OpenEditDescriptionWindow()
{
	if (Watcher)
	{
		Watcher->OpenEditDescriptionWindow();
	}
}

void FChangeDescriptionGeneratorModule::OpenDependenciesWindow()
{
	if (Watcher)
	{
		Watcher->OpenDependenciesWindow();
	}
}

void FChangeDescriptionGeneratorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);

	const FCanExecuteAction CanExecute = FCanExecuteAction::CreateLambda([]() { return ChangeDescriptionGenerator::IsChangelistProviderReady(); });
	const FSlateIcon Icon(FAppStyle::GetAppStyleSetName(), "SourceControl.ChangelistsTab");

	auto AddEntries = [this, CanExecute, Icon](FToolMenuSection& Section)
	{
		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorNew",
			LOCTEXT("NewChangelist", "New Changelist..."),
			LOCTEXT("NewChangelistTooltip", "Write a new changelist with the smart description buttons, and move files from the default changelist into it."),
			Icon,
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenNewChangelistWindow), CanExecute));

		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorSort",
			LOCTEXT("SortDefault", "Sort Default Changelist..."),
			LOCTEXT("SortDefaultTooltip", "Move the files of the default changelist to an existing or a new changelist."),
			Icon,
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenSortDefaultChangelistWindow), CanExecute));

		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorEdit",
			LOCTEXT("EditDescription", "Edit Changelist Description..."),
			LOCTEXT("EditDescriptionTooltip", "Rewrite the description of a pending changelist with the smart description buttons."),
			Icon,
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenEditDescriptionWindow), CanExecute));

		// For AI tools whose work can't be read from their logs (ChatGPT, claude.ai in a browser...).
		Section.AddSubMenu(
			"ChangeDescriptionGeneratorStartAISession",
			LOCTEXT("StartAISession", "Start AI Session"),
			LOCTEXT("StartAISessionTooltip", "For AI tools whose work can't be read, like ChatGPT or claude.ai in a browser: from now until you end the session, editor edits, saves and code or config changes on disk are listed under AI Changes as that tool's work."),
			FNewToolMenuDelegate::CreateLambda([this](UToolMenu* SubMenu)
			{
				FToolMenuSection& AgentSection = SubMenu->AddSection("Agents");
				for (const FString& Agent : AIActivity::GetManualSessionAgents())
				{
					AgentSection.AddMenuEntry(
						FName(*Agent),
						FText::FromString(Agent),
						FText::GetEmpty(),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([this, Agent]() { if (AIActivityLog) { AIActivityLog->StartManualSession(Agent); } })));
				}
			}),
			FUIAction(
				FExecuteAction(),
				FCanExecuteAction(),
				FIsActionChecked(),
				FIsActionButtonVisible::CreateLambda([this]() { return AIActivityLog && !AIActivityLog->IsManualSessionActive(); })),
			EUserInterfaceActionType::None);

		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorEndAISession",
			TAttribute<FText>::CreateLambda([this]()
			{
				return FText::Format(LOCTEXT("EndAISession", "End AI Session ({0})"),
					FText::FromString(AIActivityLog ? AIActivityLog->GetManualSessionLabel() : FString()));
			}),
			LOCTEXT("EndAISessionTooltip", "Stop counting editor edits, saves and code changes as AI work."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this]() { if (AIActivityLog) { AIActivityLog->EndManualSession(); } }),
				FCanExecuteAction(),
				FIsActionChecked(),
				FIsActionButtonVisible::CreateLambda([this]() { return AIActivityLog && AIActivityLog->IsManualSessionActive(); })));

		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorDependencies",
			LOCTEXT("GatherDependencies", "Gather Missing Dependencies..."),
			LOCTEXT("GatherDependenciesTooltip", "List the assets a changelist references that wouldn't be submitted with it (not in source control, or in another changelist), and pull them in. Fixes \"is referenced and must also be added to revision control\" when submitting."),
			Icon,
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenDependenciesWindow), CanExecute));

		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorStopAutoSort",
			TAttribute<FText>::CreateLambda([this]()
			{
				return FText::Format(LOCTEXT("StopAutoSort", "Stop Auto-Sorting to {0}"),
					FText::FromString(Watcher ? Watcher->GetAutoSortTargetName() : FString()));
			}),
			LOCTEXT("StopAutoSortTooltip", "Ask again where new files go, instead of moving them to the auto-sort changelist."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this]() { if (Watcher) { Watcher->StopAutoSorting(); } }),
				FCanExecuteAction(),
				FIsActionChecked(),
				FIsActionButtonVisible::CreateLambda([this]() { return Watcher && Watcher->HasAutoSortTarget(); })));
	};

	if (UToolMenu* ToolsMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools"))
	{
		FToolMenuSection& Section = ToolsMenu->FindOrAddSection("ChangeDescriptionGenerator", LOCTEXT("ToolsSection", "Change Description Generator"));
		AddEntries(Section);
	}

	// Right-click menu of the View Changelists window. It doesn't say which changelist was clicked, so the window
	// opens with a changelist picker.
	if (UToolMenu* ChangelistMenu = UToolMenus::Get()->ExtendMenu("SourceControl.ChangelistContextMenu"))
	{
		FToolMenuSection& Section = ChangelistMenu->FindOrAddSection("ChangeDescriptionGenerator", LOCTEXT("ChangelistMenuSection", "Change Description Generator"));
		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorEditFromChangelists",
			LOCTEXT("EditDescriptionContext", "Edit Description with Smart Buttons..."),
			LOCTEXT("EditDescriptionContextTooltip", "Rewrite the description of a pending changelist with Change Description Generator's smart buttons."),
			Icon,
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenEditDescriptionWindow), CanExecute));
		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorNewFromChangelists",
			LOCTEXT("NewChangelistContext", "New Changelist with Smart Buttons..."),
			LOCTEXT("NewChangelistContextTooltip", "Write a new changelist with Change Description Generator's smart buttons."),
			Icon,
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenNewChangelistWindow), CanExecute));
		Section.AddMenuEntry(
			"ChangeDescriptionGeneratorDependenciesFromChangelists",
			LOCTEXT("GatherDependenciesContext", "Gather Missing Dependencies..."),
			LOCTEXT("GatherDependenciesContextTooltip", "Pull in the assets a changelist references that wouldn't be submitted with it."),
			Icon,
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenDependenciesWindow), CanExecute));
	}

	// The source control (revision control) menu in the status bar.
	if (UToolMenu* SourceControlMenu = UToolMenus::Get()->ExtendMenu("StatusBar.ToolBar.SourceControl"))
	{
		FToolMenuSection& Section = SourceControlMenu->FindOrAddSection("ChangeDescriptionGenerator", LOCTEXT("StatusBarSection", "Change Description Generator"));
		AddEntries(Section);
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FChangeDescriptionGeneratorModule, ChangeDescriptionGenerator)
