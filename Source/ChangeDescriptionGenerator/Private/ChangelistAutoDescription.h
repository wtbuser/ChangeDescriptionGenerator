#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"

/** A task or bug the Auto button may mention. */
struct FAutoTask
{
	FString Id;
	FString Title;
	FString InsertText;
	/** Assigned to the user, or open in a browser tab now: a weaker match is enough than for one from the history. */
	bool bCurrent = false;
};

/** Everything the Auto button knows about a changelist. Gathered by GatherAutoInput, so the rules can be tested without an editor. */
struct FAutoDescriptionInput
{
	TArray<FChangelistFile> Files;
	/** Asset class name ("StaticMesh") by package name. When it's missing (deleted assets), the name prefix is used. */
	TMap<FString, FString> ClassByPackage;
	/** The packages of this changelist that each package references. */
	TMap<FString, TArray<FString>> ReferencesByPackage;
	/** Editor edits by transaction title ("Move Actors"), for each package. */
	TMap<FString, TMap<FString, int32>> EditsByPackage;
	TArray<FAutoTask> Tasks;
	/** One line per AI session that worked on these files. */
	TArray<FString> AILines;
	/** The prefix of the matching path rules. When there is one, no department is guessed. */
	FString RulePrefix;
	/** The project's own department list: a department that isn't in it is never written. */
	TArray<FString> Departments;
	FString DepartmentFormat = TEXT("[{0}] ");
	/** What is already written: departments, tasks and AI lines found there aren't repeated. */
	FString ExistingText;
	/** ExistingText already mentions a task. */
	bool bHasTask = false;
};

/** The rules behind the Auto button. Everything runs on this machine, and what isn't clear is left out. */
namespace ChangeDescriptionGenerator
{
	/** Collects what is known about the files: asset registry, undo history, tasks and AI sessions already loaded. */
	FAutoDescriptionInput GatherAutoInput(const TArray<FChangelistFile>& Files, const FString& ExistingText);

	/** The most important change on the first line, the rest on the second, AI sessions below. Empty without files. */
	FString DraftDescription(const FAutoDescriptionInput& Input);

	/**
	 * Adds a draft to what is written, without touching the user's text. A previous draft that wasn't edited is replaced,
	 * so clicking Auto twice doesn't repeat it.
	 */
	FString MergeDraft(const FString& ExistingText, const FString& PreviousDraft, const FString& Draft);

	/** Takes an unedited previous draft out of the text. */
	FString RemoveDraft(const FString& Text, const FString& PreviousDraft);
}
