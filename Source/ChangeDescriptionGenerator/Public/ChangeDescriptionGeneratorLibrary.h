#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ChangeDescriptionGeneratorLibrary.generated.h"

/**
 * Lets AI agents (and Editor Utility scripts) say what they changed, for the AI Changes button of the changelist window.
 *
 * From Python, e.g. through an Unreal MCP server that runs editor Python:
 *     unreal.ChangeDescriptionGeneratorLibrary.add_ai_note("Claude", "Added a door spawner to Arena", ["/Game/Maps/Arena", "Source/Game/DoorSpawner.cpp"])
 *
 * Agents working outside the editor can append the same JSON line to the notes file (see GetAINotesFile) themselves:
 *     {"time": "2026-11-21T14:02:00Z", "agent": "Codex", "summary": "...", "files": ["Source/Game/DoorSpawner.cpp"]}
 */
UCLASS()
class CHANGEDESCRIPTIONGENERATOR_API UChangeDescriptionGeneratorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Records what an AI agent did, for the changelist description.
	 * @param Agent    Who did it, e.g. "Claude", "ChatGPT", "Codex".
	 * @param Summary  One line about the change, e.g. "Added a door spawner to Arena".
	 * @param Files    Files changed: package names (/Game/Maps/Arena) or file paths, absolute or relative to the project.
	 */
	UFUNCTION(BlueprintCallable, Category = "Change Description Generator")
	static void AddAINote(const FString& Agent, const FString& Summary, const TArray<FString>& Files);

	/** The notes file (Saved/ChangeDescriptionGenerator/AINotes.jsonl): one JSON object per line. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Change Description Generator")
	static FString GetAINotesFile();
};
