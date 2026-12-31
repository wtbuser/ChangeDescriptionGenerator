#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"
#include "Misc/ITransaction.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FTransactionObjectEvent;
class UPackage;
class UTransBuffer;

/** One piece of AI work: a session of an AI coding tool, a note an agent left, or a session marked by hand. */
struct FAISession
{
	/** "Claude Code", "Codex", or the agent named in a note or a manual session ("ChatGPT"...). */
	FString Agent;
	/** What was asked or done: the session's summary, its first prompt, or the note. */
	FString Title;
	FDateTime StartUtc;
	FDateTime EndUtc;
	/** Files edited (code, config...), as absolute normalized paths. */
	TArray<FString> Files;
	/**
	 * Code and config files of the project modified on disk while the session ran, but not by the tool's own edit
	 * tools (e.g. edited through shell commands). They may also be the user's own edits made meanwhile.
	 */
	TArray<FString> FilesChangedDuring;
	/** Assets touched, as package names: from MCP tool inputs, or named in a note. */
	TArray<FString> Assets;
	/** MCP and other tool calls, by tool name. */
	TMap<FString, int32> ToolCalls;
	/** Where it was read from (a session log, the notes file), for the tooltip. */
	FString Source;
	/** Marked by hand with Tools > Start AI Session: the editor's edits and saves in the window are the AI's. */
	bool bManual = false;
	/** A manual session that hasn't been ended yet. */
	bool bActive = false;
};

/**
 * Remembers, with times, the editor's undoable edits (transactions) and package saves, and the AI sessions started by
 * hand. In memory only, a few thousand entries at most. Edits made by an AI through an Unreal MCP server go through the
 * same editor operations, so they show up here even when the tool's own log says little.
 */
class FAIActivityLog : public TSharedFromThis<FAIActivityLog>
{
public:
	void Initialize();
	void Shutdown();

	/** For AI tools whose work can't be read (ChatGPT, claude.ai in a browser...): treat what happens from now on as AI work. */
	void StartManualSession(const FString& Agent);
	/** Ends the session and looks for code and config files changed on disk meanwhile. */
	void EndManualSession();
	bool IsManualSessionActive() const { return bManualSessionActive; }
	FString GetManualSessionLabel() const;
	/** Finished manual sessions, and the active one. */
	TArray<FAISession> GetManualSessions() const;

	/** Editor edits (by transaction title, with counts) and saved packages between two times. */
	void Describe(const FDateTime& StartUtc, const FDateTime& EndUtc, TMap<FString, int32>& OutEdits, TArray<FString>& OutSavedPackages) const;

	/** The edits made to a package since the editor started, by transaction title. Undone edits don't count. */
	TMap<FString, int32> GetPackageEdits(const FString& PackageName) const;
	/** Once a package is submitted or reverted, its edits aren't part of the next change. */
	void ForgetPackageEdits(const FString& PackageName);

private:
	void HandleObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event);
	void HandleTransactionStateChanged(const FTransactionContext& Context, ETransactionStateEventType State);
	void HandlePackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext SaveContext);

	struct FEvent
	{
		FDateTime TimeUtc;
		FString Text;
	};
	TArray<FEvent> Transactions;
	TArray<FEvent> Saves;

	struct FPackageEdit
	{
		FGuid TransactionId;
		FName PackageName;
		FString Title;
		bool bUndone = false;
	};
	TArray<FPackageEdit> PackageEdits;
	/** The packages changed by the transaction being finalized. */
	TSet<FName> TransactedPackages;

	TArray<FAISession> ManualSessions;
	FAISession ActiveManualSession;
	bool bManualSessionActive = false;

	TWeakObjectPtr<UTransBuffer> TransBuffer;
	FDelegateHandle TransactionHandle;
	FDelegateHandle ObjectTransactedHandle;
	FDelegateHandle PackageSavedHandle;
};

/**
 * Reads the local session logs of AI coding tools, on a worker thread, and keeps the sessions that worked on this
 * project. Results are cached for 20 seconds.
 *
 * Claude Code (terminal, desktop app, IDE extensions): ~/.claude/projects/<project>/<session>.jsonl. Each line is a
 * message; the plugin keeps the session summary or first prompt, the files changed by Edit / Write / MultiEdit /
 * NotebookEdit, and the MCP tool calls (mcp__server__tool) with the /Game/... assets in their inputs.
 * Codex CLI: ~/.codex/sessions/YYYY/MM/DD/rollout-*.jsonl. The plugin keeps the first prompt, the files named in
 * apply_patch ("*** Update File: ..."), and the other tool calls.
 */
class FAIActivityScanner : public TSharedFromThis<FAIActivityScanner>
{
public:
	void RequestScan(double MinInterval = 20.0);

	bool IsScanning() const { return bScanning; }
	const FString& GetStatus() const { return Status; }
	const TArray<FAISession>& GetSessions() const { return Sessions; }

private:
	bool bScanning = false;
	double LastScanTime = 0.0;
	TArray<FAISession> Sessions;
	FString Status;
};

namespace AIActivity
{
	/**
	 * Records a note about AI work, for the AI Changes button. Appends a line to the notes file, which agents outside
	 * the editor can also append to directly. Files can be paths (relative to the project or absolute) or package names.
	 */
	void AddNote(const FString& Agent, const FString& Summary, const TArray<FString>& Files);

	/** The agents offered by "Start AI Session": ChatGPT, Claude, Copilot, Gemini, Cursor, Other AI. */
	TArray<FString> GetManualSessionAgents();

	/** Saved/ChangeDescriptionGenerator/AINotes.jsonl, as an absolute path. */
	FString GetNotesFile();

	/** The notes of the last Days days. */
	TArray<FAISession> ReadNotes(int32 Days);

	/**
	 * What AI Changes would insert for each session that worked on any of the files, the one with the most files first.
	 * Files that merely changed on disk while a session ran don't count: they may be the user's own edits.
	 */
	TArray<FString> DescribeSessionsTouching(const TArray<FChangelistFile>& ChangelistFiles, const TArray<FAISession>& Sessions, const FAIActivityLog& Log);

	/**
	 * Entries for the AI Changes button. Sessions that touched any of ChangelistFiles come first, under
	 * "Touched these files", with one entry that sums them all up.
	 */
	TArray<FChangelistSuggestion> BuildSuggestions(const TArray<FChangelistFile>& ChangelistFiles, const TArray<FAISession>& Sessions, const FAIActivityLog& Log);
}
