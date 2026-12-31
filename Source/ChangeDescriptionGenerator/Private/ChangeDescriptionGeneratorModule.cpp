#include "ChangeDescriptionGeneratorModule.h"

#include "AIActivity.h"
#include "BrowserTaskScanner.h"
#include "ChangeDescriptionGeneratorCommands.h"
#include "ChangelistOperations.h"
#include "ChangelistSubmitCheck.h"
#include "ChangelistSuggestions.h"
#include "ChangelistWatcher.h"
#include "JiraTaskSource.h"
#include "LevelEditor.h"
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

	RegisterCommands();
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FChangeDescriptionGeneratorModule::RegisterMenus));
}

void FChangeDescriptionGeneratorModule::RegisterCommands()
{
	FChangeDescriptionGeneratorCommands::Register();
	if (IsRunningCommandlet() || !FModuleManager::Get().ModuleExists(TEXT("LevelEditor")))
	{
		return;
	}

	const FChangeDescriptionGeneratorCommands& Commands = FChangeDescriptionGeneratorCommands::Get();
	const FCanExecuteAction CanExecute = FCanExecuteAction::CreateLambda([]() { return ChangeDescriptionGenerator::IsChangelistProviderReady(); });

	FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
	CommandList = LevelEditor.GetGlobalLevelEditorActions();
	CommandList->MapAction(Commands.EditDescription, FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenEditDescriptionWindow), CanExecute);
	CommandList->MapAction(Commands.NewChangelist, FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenNewChangelistWindow), CanExecute);
	CommandList->MapAction(Commands.SortDefault, FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenSortDefaultChangelistWindow), CanExecute);
	CommandList->MapAction(Commands.GatherDependencies, FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenDependenciesWindowForLast), CanExecute);
}

void FChangeDescriptionGeneratorModule::UnregisterCommands()
{
	if (CommandList.IsValid() && FChangeDescriptionGeneratorCommands::IsRegistered())
	{
		const FChangeDescriptionGeneratorCommands& Commands = FChangeDescriptionGeneratorCommands::Get();
		CommandList->UnmapAction(Commands.EditDescription);
		CommandList->UnmapAction(Commands.NewChangelist);
		CommandList->UnmapAction(Commands.SortDefault);
		CommandList->UnmapAction(Commands.GatherDependencies);
	}
	CommandList.Reset();
	FChangeDescriptionGeneratorCommands::Unregister();
}

void FChangeDescriptionGeneratorModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	UnregisterCommands();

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

void FChangeDescriptionGeneratorModule::OpenDependenciesWindow(const FString& ChangelistName)
{
	if (Watcher)
	{
		Watcher->OpenDependenciesWindow(ChangelistName);
	}
}

void FChangeDescriptionGeneratorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);

	const FCanExecuteAction CanExecute = FCanExecuteAction::CreateLambda([]() { return ChangeDescriptionGenerator::IsChangelistProviderReady(); });
	const FSlateIcon Icon(FAppStyle::GetAppStyleSetName(), "SourceControl.ChangelistsTab");

	auto AddEntries = [this, CanExecute, Icon](FToolMenuSection& Section)
	{
		const FChangeDescriptionGeneratorCommands& Commands = FChangeDescriptionGeneratorCommands::Get();
		if (CommandList.IsValid())
		{
			// Through the command list, so the menu shows each shortcut.
			Section.AddMenuEntryWithCommandList(Commands.NewChangelist, CommandList, TAttribute<FText>(), TAttribute<FText>(), Icon);
			Section.AddMenuEntryWithCommandList(Commands.SortDefault, CommandList, TAttribute<FText>(), TAttribute<FText>(), Icon);
			Section.AddMenuEntryWithCommandList(Commands.EditDescription, CommandList,
				TAttribute<FText>::CreateLambda([this]()
				{
					const FString Last = Watcher ? Watcher->GetLastChangelistName() : FString();
					return Last.IsEmpty()
						? LOCTEXT("EditDescriptionMenu", "Edit Changelist Description...")
						: FText::Format(LOCTEXT("EditDescriptionMenuLast", "Edit Changelist Description... ({0})"), FText::FromString(Last));
				}),
				TAttribute<FText>(), Icon);
			Section.AddMenuEntryWithCommandList(Commands.GatherDependencies, CommandList, TAttribute<FText>(), TAttribute<FText>(), Icon);
		}
		else
		{
			Section.AddMenuEntry("ChangeDescriptionGeneratorNew", Commands.NewChangelist->GetLabel(), Commands.NewChangelist->GetDescription(), Icon,
				FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenNewChangelistWindow), CanExecute));
			Section.AddMenuEntry("ChangeDescriptionGeneratorSort", Commands.SortDefault->GetLabel(), Commands.SortDefault->GetDescription(), Icon,
				FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenSortDefaultChangelistWindow), CanExecute));
			Section.AddMenuEntry("ChangeDescriptionGeneratorEdit", Commands.EditDescription->GetLabel(), Commands.EditDescription->GetDescription(), Icon,
				FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenEditDescriptionWindow), CanExecute));
			Section.AddMenuEntry("ChangeDescriptionGeneratorDependencies", Commands.GatherDependencies->GetLabel(), Commands.GatherDependencies->GetDescription(), Icon,
				FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenDependenciesWindowForLast), CanExecute));
		}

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
			"ChangeDescriptionGeneratorStopAutoSort",
			TAttribute<FText>::CreateLambda([this]()
			{
				return FText::Format(LOCTEXT("StopAutoSortMenu", "Stop Auto-Sorting to {0}"),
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

	// A toolbar button in the level editor: every entry, one click away.
	if (UToolMenu* Toolbar = UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar.User"))
	{
		FToolMenuSection& Section = Toolbar->FindOrAddSection("ChangeDescriptionGenerator");
		Section.AddEntry(FToolMenuEntry::InitComboButton(
			"ChangeDescriptionGeneratorToolbar",
			FUIAction(),
			FNewToolMenuDelegate::CreateLambda([AddEntries](UToolMenu* Menu)
			{
				FToolMenuSection& MenuSection = Menu->AddSection("Changelists", LOCTEXT("ToolbarSection", "Changelists"));
				AddEntries(MenuSection);
			}),
			LOCTEXT("ToolbarLabel", "Changelists"),
			LOCTEXT("ToolbarTooltip", "Change Description Generator: new changelist, sort the default changelist, edit a description (add to it or replace it), gather missing dependencies."),
			Icon));
	}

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
			FUIAction(FExecuteAction::CreateRaw(this, &FChangeDescriptionGeneratorModule::OpenDependenciesWindowForLast), CanExecute));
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
