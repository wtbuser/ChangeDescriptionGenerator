#pragma once

#include "CoreMinimal.h"
#include "ISourceControlChangelist.h"
#include "ISourceControlState.h"

/** Why a file is in a changelist. */
enum class EChangelistFileKind : uint8
{
	CheckedOut,
	Added,
	Deleted,
	Other,
};

/** A file in a pending changelist. */
struct FChangelistFile
{
	/** Absolute path, as source control reports it. */
	FString Filename;
	/** Package name (/Game/Maps/Arena) when the file is an asset, otherwise empty. */
	FString PackageName;
	/**
	 * What the user sees: the package name for an asset, the path relative to the project for other files, and
	 * "BP_Door_12 (Arena)" for a World Partition actor (one file per actor) instead of its hashed file name.
	 */
	FString DisplayName;
	/** Asset or file name without its path (Arena). For a World Partition actor, its hashed file name. */
	FString ShortName;
	/** World Partition actors: the actor's label (BP_Door_12), or its class when it isn't loaded. Empty otherwise. */
	FString ActorLabel;
	/** The level the file belongs to: the level itself, or the level of an external actor. Empty otherwise. */
	FString LevelPackageName;
	/** A World Partition actor or object file (__ExternalActors__ / __ExternalObjects__). */
	bool bIsExternalActor = false;
	EChangelistFileKind Kind = EChangelistFileKind::Other;

	bool IsAsset() const { return !PackageName.IsEmpty(); }
	FString GetLevelName() const;
	/**
	 * The name to list: ShortName, and for a World Partition actor its label in parentheses,
	 * "58E3PLY8JFYHUCC81NRKQ2 (BP_Door_12)", with the level when bWithLevel ("... (BP_Door_12, Arena)").
	 */
	FString GetListName(bool bWithLevel) const;
	/** The name to insert in a description: the actor label for a World Partition actor, otherwise ShortName. */
	FString GetFriendlyName() const { return bIsExternalActor && !ActorLabel.IsEmpty() ? ActorLabel : ShortName; }
};

/** A pending changelist, as last reported by source control. */
struct FPendingChangelistInfo
{
	FSourceControlChangelistPtr Changelist;
	/** The changelist number, or "Default". */
	FString Name;
	FString Description;
	bool bIsDefault = false;
	TArray<FChangelistFile> Files;

	/** "1234 - First line of the description". */
	FString GetLabel() const;
};

/** One entry of a smart button drop-down. */
struct FChangelistSuggestion
{
	/** Shown in the drop-down. */
	FString Label;
	FString Tooltip;
	/** Inserted in the description on click. */
	FString InsertText;
	/** Inserted on Shift+click instead (full path, URL...), when not empty. */
	FString AltInsertText;
	/** Consecutive suggestions with the same section are listed under one heading. */
	FString Section;
};

/** What the changelist window did. */
struct FChangelistPromptResult
{
	/** Files were moved to (or created in) Target. False when the files were left in the default changelist. */
	bool bMoved = false;
	FSourceControlChangelistPtr Target;
	FString TargetName;
	FString TargetDescription;
	/** Send future files to Target without asking, for the rest of the session. */
	bool bSticky = false;
	/** The description of Target was changed. */
	bool bEdited = false;
};
