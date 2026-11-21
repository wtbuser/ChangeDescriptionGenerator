#include "ChangeDescriptionGeneratorLibrary.h"

#include "AIActivity.h"

void UChangeDescriptionGeneratorLibrary::AddAINote(const FString& Agent, const FString& Summary, const TArray<FString>& Files)
{
	AIActivity::AddNote(Agent, Summary, Files);
}

FString UChangeDescriptionGeneratorLibrary::GetAINotesFile()
{
	return AIActivity::GetNotesFile();
}
