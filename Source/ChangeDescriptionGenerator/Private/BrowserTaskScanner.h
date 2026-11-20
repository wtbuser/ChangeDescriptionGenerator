#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"

/** A task or bug found in a browser tab or in the browser history. */
struct FBrowserTask
{
	FString Tracker;
	FString Id;
	FString Title;
	FString Url;
	FString Browser;
	FString InsertFormat;
	FDateTime LastVisitUtc;
	/** Found in the browser's current session (an open tab), not only in its history. */
	bool bOpenTab = false;

	FString FormatInsertText() const;
};

/**
 * Finds tasks and bugs (Jira, Azure DevOps, GitHub, ShotGrid... see the tracker patterns) in the open tabs and the recent
 * history of the browsers installed on this machine. Scans run on a worker thread; results are cached.
 *
 * Chromium browsers (Chrome, Edge, Brave, Vivaldi, Opera, Chromium): open tabs come from the session files
 * (Sessions/Session_*), titles and history from the "History" database.
 * Firefox: open tabs come from sessionstore-backups/recovery.jsonlz4, history from places.sqlite.
 * Databases are copied to Saved/ChangeDescriptionGenerator first, because the browser keeps them locked while it runs.
 */
class FBrowserTaskScanner : public TSharedFromThis<FBrowserTaskScanner>
{
public:
	/** Starts a scan unless one is running, or the last one finished less than MinInterval seconds ago. */
	void RequestScan(double MinInterval = 30.0);

	bool IsScanning() const { return bScanning; }
	bool HasScanned() const { return LastScanTime > 0.0; }
	const TArray<FBrowserTask>& GetTasks() const { return Tasks; }
	/** e.g. "12 tasks from Chrome, Firefox" or why nothing was found. */
	const FString& GetStatus() const { return Status; }

	TArray<FChangelistSuggestion> GetSuggestions() const;

private:
	bool bScanning = false;
	double LastScanTime = 0.0;
	TArray<FBrowserTask> Tasks;
	FString Status;
};
