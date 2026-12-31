#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Templates/UniquePtr.h"

class FAIActivityLog;
class FAIActivityScanner;
class FBrowserTaskScanner;
class FChangelistSubmitCheck;
class FJiraTaskSource;
class FChangelistSuggestions;
class FChangelistWatcher;

class FChangeDescriptionGeneratorModule : public IModuleInterface
{
public:
	FChangeDescriptionGeneratorModule();
	virtual ~FChangeDescriptionGeneratorModule() override;

	static FChangeDescriptionGeneratorModule& Get();
	static bool IsAvailable();

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** Opens the window to write a new changelist, optionally taking files from the default changelist. */
	void OpenNewChangelistWindow();

	/** Opens the window for every file currently in the default changelist. */
	void OpenSortDefaultChangelistWindow();

	/** Opens the window to rewrite the description of a pending changelist with the smart buttons. */
	void OpenEditDescriptionWindow();

	/** Opens the window listing the files a changelist references that wouldn't be submitted with it: on ChangelistName, else the one used last. */
	void OpenDependenciesWindow(const FString& ChangelistName = FString());
	/** For the menus and shortcut (delegates can't use the default argument). */
	void OpenDependenciesWindowForLast() { OpenDependenciesWindow(); }

	FChangelistSuggestions& GetSuggestions() const { return *Suggestions; }
	TSharedRef<FBrowserTaskScanner> GetBrowserScanner() const { return BrowserScanner.ToSharedRef(); }
	TSharedRef<FJiraTaskSource> GetJiraSource() const { return JiraSource.ToSharedRef(); }
	TSharedRef<FAIActivityScanner> GetAIScanner() const { return AIScanner.ToSharedRef(); }
	TSharedRef<FAIActivityLog> GetAIActivityLog() const { return AIActivityLog.ToSharedRef(); }

private:
	void RegisterMenus();
	void RegisterCommands();
	void UnregisterCommands();

	/** The level editor's global actions, where the shortcuts are mapped. */
	TSharedPtr<class FUICommandList> CommandList;

	TUniquePtr<FChangelistSuggestions> Suggestions;
	TSharedPtr<FBrowserTaskScanner> BrowserScanner;
	TSharedPtr<FJiraTaskSource> JiraSource;
	TSharedPtr<FAIActivityScanner> AIScanner;
	TSharedPtr<FAIActivityLog> AIActivityLog;
	TSharedPtr<FChangelistWatcher> Watcher;
	TSharedPtr<FChangelistSubmitCheck> SubmitCheck;
};
