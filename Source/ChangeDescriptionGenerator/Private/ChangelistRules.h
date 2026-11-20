#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"

struct FChangeDescriptionGeneratorPathRule;

/** Path rules, changelist suggestions and description checks. */
namespace ChangeDescriptionGenerator
{
	/** The enabled path rules matching any of the files. Empty when path rules are off (project) or ignored (user). */
	TArray<const FChangeDescriptionGeneratorPathRule*> MatchPathRules(const TArray<FChangelistFile>& Files);

	/** The description prefixes of the matching path rules, e.g. "[Audio] ". */
	FString GetDescriptionPrefix(const TArray<FChangelistFile>& Files);

	struct FChangelistGuess
	{
		/** Changelist name (number), empty when there is no good guess. */
		FString Name;
		/** Shown under the changelist picker, e.g. "has other changes to Arena". */
		FString Reason;
	};

	/**
	 * The pending changelist the files most likely belong to: one matching a path rule's keyword, then one with other
	 * changes to the same level, then one with files from the same folder, then the one used last.
	 */
	FChangelistGuess GuessChangelist(const TArray<FChangelistFile>& Files, const TArray<FPendingChangelistInfo>& Changelists, const FString& LastUsedName);

	/** Warnings for a description, per Project Settings > Change Description Generator > Description Checks. Empty when checks are off. */
	TArray<FText> CheckDescription(const FString& Description);
}
