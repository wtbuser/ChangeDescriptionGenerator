#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"

/** Thin wrappers around the source control changelist operations. */
namespace ChangeDescriptionGenerator
{
	/** Source control is enabled, connected, and the provider has changelists (Perforce, Unity Version Control...). */
	bool IsChangelistProviderReady();

	/** Full, normalized path, so the same file always compares equal. */
	FString NormalizeFilename(const FString& Filename);

	/** The file is in the project's folder (engine and engine-plugin content isn't). */
	bool IsInProject(const FString& Filename);

	/** True when the file is pending in any changelist (checked out, added or deleted). */
	bool IsPending(const ISourceControlState& State);

	FChangelistFile MakeFile(const FSourceControlStateRef& State);

	/** For a World Partition actor package ("/Game/__ExternalActors__/Maps/Arena/A/BC/DEF123"), its level ("/Game/Maps/Arena"). */
	bool GetExternalPackageLevel(const FString& PackageName, FString& OutLevelPackageName);

	/** The pending changelists from the source control cache, default first, then by number. */
	TArray<FPendingChangelistInfo> GetCachedChangelists();

	/** Asks source control for the pending changelists and their files. OnComplete runs on the game thread. */
	void RefreshChangelists(TFunction<void(bool bSuccess)> OnComplete);

	/** Creates a pending changelist and moves the files into it. */
	FSourceControlChangelistPtr CreateChangelist(const FString& Description, const TArray<FString>& Files, FText& OutError);

	/** The changelist number (or "Default"), from the source control cache. */
	FString GetChangelistName(const FSourceControlChangelistPtr& Changelist);

	/** Moves files to another pending changelist. */
	bool MoveFiles(const FSourceControlChangelistPtr& Destination, const TArray<FString>& Files, FText& OutError);

	/** Changes the description of a pending changelist. */
	bool EditDescription(const FSourceControlChangelistPtr& Changelist, const FString& Description, FText& OutError);

	/** The first line of a description, shortened to MaxLength characters. */
	FString FirstLine(const FString& Text, int32 MaxLength = 80);

	/** "just now", "5 min ago", "3 h ago", "2 days ago". */
	FString FormatTimeAgo(const FDateTime& UtcTime);

	FText GetKindText(EChangelistFileKind Kind);
	FLinearColor GetKindColor(EChangelistFileKind Kind);
}
