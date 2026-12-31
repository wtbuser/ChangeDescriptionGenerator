#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"
#include "ChangelistDependencies.h"
#include "Containers/Ticker.h"

class ISourceControlProvider;
class SChangelistDependencies;
class SChangelistPrompt;
class SNotificationItem;
enum class EChangelistPromptMode : uint8;

/**
 * Notices files that land in the default changelist and asks where they belong.
 *
 * The engine has no hook to choose the changelist before it marks a file for add or checks it out: those always go to
 * the default changelist. So the watcher listens to source control state changes, and when a pending file it hasn't
 * seen before shows up, it refreshes the pending changelists and looks for new files in the default one. They are then
 * moved to the changelist the user picks (or the session's auto-sort target), right after they arrive.
 */
class FChangelistWatcher : public TSharedFromThis<FChangelistWatcher>
{
public:
	void Initialize();
	void Shutdown();

	/** Opens the window to create a changelist, offering the files of the default changelist. */
	void OpenNewChangelistWindow();

	/** Opens the window for every file currently in the default changelist. */
	void OpenSortDefaultChangelistWindow();

	/** Opens the window to add to (or rewrite) the description of a pending changelist: the one used last, or ChangelistName. */
	void OpenEditDescriptionWindow(const FString& ChangelistName = FString());

	/** Opens the window listing the files a changelist references that wouldn't be submitted with it. */
	void OpenDependenciesWindow(const FString& ChangelistName = FString());

	/** The changelist used last (moved to, created, or edited), which the Edit window opens on. */
	const FString& GetLastChangelistName() const { return LastTargetName; }

	bool HasAutoSortTarget() const { return AutoSortTarget.IsValid(); }
	const FString& GetAutoSortTargetName() const { return AutoSortTargetName; }
	void StopAutoSorting();

private:
	void BindProvider(ISourceControlProvider& Provider);
	void UnbindProvider();
	void HandleProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider);
	void HandleStateChanged();
	bool Tick(float DeltaTime);

	/** Cheap check on the file cache: is there a pending file we don't know about? Also forgets reverted files. */
	bool HasUnknownPendingFiles();
	bool ShouldCatch(const FChangelistFile& File) const;
	bool CanPromptNow() const;

	void StartRefresh(bool bBaseline);
	void HandleRefreshComplete(bool bSuccess, bool bBaseline);

	void RouteArrivedFiles();
	bool MoveToAutoSortTarget(const TArray<FChangelistFile>& Files);
	void ShowArrivedNotification(const TArray<FChangelistFile>& Files);
	/** Opens the "which changelist?" window, with the likely changelist selected and the path rules' prefix ready. */
	void OpenSortPrompt(const TArray<FChangelistFile>& Files);
	void OpenPrompt(EChangelistPromptMode Mode, const TArray<FChangelistFile>& Files, bool bFilesChecked,
		const FString& PreferredName = FString(), const FString& PreferredReason = FString(), const FString& InitialDescription = FString());
	void HandlePromptFinished(const FChangelistPromptResult& Result);
	/** After files were moved: look for what the changelist references and is missing, once the refresh is done. */
	void RequestDependencyCheck(const FString& ChangelistName, bool bOpenWindow);
	void RunPendingDependencyCheck();
	void ShowDependenciesWindow(const FString& ChangelistName, const TArray<FMissingDependency>* Dependencies);
	void ShowToast(const FText& Text, bool bSuccess);
	/** A toast with an "Edit Description..." link that reopens the editor on that changelist. */
	void ShowToastWithEditLink(const FText& Text, const FString& ChangelistName);

	/** Files in any pending changelist, as of the last refresh (normalized full paths). */
	TSet<FString> KnownFiles;
	bool bHasBaseline = false;
	bool bRefreshInFlight = false;
	double NextBaselineAttempt = 0.0;
	/** When to look for new files, 0 when nothing is scheduled. */
	double CheckDueTime = 0.0;

	/** Files that arrived in the default changelist and haven't been routed yet (e.g. waiting for PIE to end). */
	TArray<FChangelistFile> ArrivedFiles;
	/** Files waiting behind the "files were placed in the default changelist" notification. */
	TArray<FChangelistFile> NotifiedFiles;
	TWeakPtr<SNotificationItem> ArrivedNotification;

	TArray<FPendingChangelistInfo> LatestChangelists;

	/** Session-only: send new files here without asking. */
	FSourceControlChangelistPtr AutoSortTarget;
	FString AutoSortTargetName;
	/** The changelist picked last, selected first next time. */
	FString LastTargetName;

	TWeakPtr<SChangelistPrompt> Prompt;
	TWeakPtr<SChangelistDependencies> DependenciesWindow;

	/** The changelist to check for missing dependencies at the end of the next refresh. */
	FString PendingDependencyCheck;
	bool bPendingDependencyWindow = false;
	int32 PendingDependencyRetries = 0;

	ISourceControlProvider* BoundProvider = nullptr;
	FDelegateHandle StateChangedHandle;
	FDelegateHandle ProviderChangedHandle;
	FTSTicker::FDelegateHandle TickerHandle;
};
