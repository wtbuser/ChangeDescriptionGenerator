#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"

/** Why a referenced asset isn't submitted along with the changelist. */
enum class EDependencyProblem : uint8
{
	/** Never added to source control. Submitting without it leaves a broken reference for everyone else. */
	NotInSourceControl,
	/** Marked for add, but in another changelist (or the default one). */
	AddedElsewhere,
	/** In the depot, with local changes in another changelist. The depot version may do: optional. */
	ModifiedElsewhere,
};

/** An asset that the changelist references, and that isn't in it. */
struct FMissingDependency
{
	FChangelistFile File;
	EDependencyProblem Problem = EDependencyProblem::NotInSourceControl;
	/** Needed for the submit to pass validation (hard reference, not in the depot). Others are offered unchecked. */
	bool bRequired = true;
	/** A soft reference only. */
	bool bSoftReference = false;
	/** The friendly name of an asset of the changelist (or of another dependency) that references it. */
	FString ReferencedBy;
	/** Where it is now: the changelist's name ("1234", "Default"), empty when it isn't in source control. */
	FString ChangelistName;
	FString ChangelistDescription;

	/** "Not in source control", "In changelist 1234 - Barrels", "In the default changelist"... */
	FText GetLocationText() const;
};

namespace ChangeDescriptionGenerator
{
	/**
	 * The project assets that the files of a changelist reference (directly, or through other missing assets), and that
	 * wouldn't be submitted with it. Uses the asset registry for references and source control for where each file is.
	 * @param Files            The files of the changelist (and any about to be moved into it).
	 * @param TargetName       The changelist's name ("1234", "Default").
	 * @param Changelists      The pending changelists, to say where each file is.
	 * @param bUpdateStatus    Ask source control for the state of the referenced files first (synchronous).
	 * @param bIncludeSoft     Also follow soft references (listed as optional).
	 */
	TArray<FMissingDependency> FindMissingDependencies(const TArray<FChangelistFile>& Files, const FString& TargetName,
		const TArray<FPendingChangelistInfo>& Changelists, bool bUpdateStatus, bool bIncludeSoft);

	/** Marks the files that aren't in source control for add, then moves every dependency into the target changelist. */
	bool PullDependencies(const FSourceControlChangelistPtr& Target, const TArray<FMissingDependency>& Dependencies, FText& OutError);
}
