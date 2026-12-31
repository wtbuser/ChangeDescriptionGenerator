#include "ChangelistSubmitCheck.h"

#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistDependencies.h"
#include "ChangelistOperations.h"
#include "ChangelistRules.h"
#include "ISourceControlChangelist.h"
#include "ISourceControlChangelistState.h"
#include "ISourceControlProvider.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DataValidation.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

void FChangelistSubmitCheck::Initialize()
{
	if (GIsRunning)
	{
		// Enabled while the editor was already running.
		Register();
	}
	else
	{
		InitCompleteHandle = FCoreDelegates::OnFEngineLoopInitComplete.AddSP(this, &FChangelistSubmitCheck::Register);
	}
}

void FChangelistSubmitCheck::Shutdown()
{
	FCoreDelegates::OnFEngineLoopInitComplete.Remove(InitCompleteHandle);

	if (bRegistered && FModuleManager::Get().IsModuleLoaded("SourceControl"))
	{
		ISourceControlModule& SourceControl = ISourceControlModule::Get();
		if (SourceControl.GetRegisteredPreSubmitDataValidation().GetHandle() == RegisteredHandle)
		{
			// Hand the slot back to whoever had it before us.
			if (PreviousValidation.IsBound())
			{
				SourceControl.RegisterPreSubmitDataValidation(PreviousValidation);
			}
			else
			{
				SourceControl.UnregisterPreSubmitDataValidation();
			}
		}
		// Otherwise someone wrapped us; our delegate is bound to a shared pointer, so it just stops doing anything.
	}
	bRegistered = false;
}

void FChangelistSubmitCheck::Register()
{
	if (bRegistered || !FModuleManager::Get().IsModuleLoaded("SourceControl"))
	{
		return;
	}
	bRegistered = true;

	ISourceControlModule& SourceControl = ISourceControlModule::Get();
	PreviousValidation = SourceControl.GetRegisteredPreSubmitDataValidation();
	const FSourceControlPreSubmitDataValidationDelegate Ours = FSourceControlPreSubmitDataValidationDelegate::CreateSP(this, &FChangelistSubmitCheck::Validate);
	RegisteredHandle = Ours.GetHandle();
	SourceControl.RegisterPreSubmitDataValidation(Ours);
}

void FChangelistSubmitCheck::Validate(FSourceControlChangelistPtr Changelist, EDataValidationResult& OutResult, TArray<FText>& OutErrors, TArray<FText>& OutWarnings)
{
	// Defensive: never loop if another plugin chained back to us.
	if (bValidating)
	{
		return;
	}
	TGuardValue<bool> Guard(bValidating, true);

	PreviousValidation.ExecuteIfBound(Changelist, OutResult, OutErrors, OutWarnings);

	const UChangeDescriptionGeneratorProjectSettings* Settings = GetDefault<UChangeDescriptionGeneratorProjectSettings>();
	if (!Changelist.IsValid())
	{
		return;
	}
	const FSourceControlChangelistStatePtr State = ISourceControlModule::Get().GetProvider().GetState(Changelist.ToSharedRef(), EStateCacheUsage::Use);
	if (!State.IsValid())
	{
		return;
	}

	// Warnings only: the decision to submit stays with the user.
	// The default changelist has no description until the Submit dialog asks for one: nothing to check yet.
	if (Settings->bCheckDescriptions && Settings->bCheckOnSubmit && !Changelist->IsDefault())
	{
		for (const FText& Warning : ChangeDescriptionGenerator::CheckDescription(State->GetDescriptionText().ToString()))
		{
			OutWarnings.Add(FText::Format(LOCTEXT("SubmitWarning", "Changelist {0} description: {1}"), State->GetDisplayText(), Warning));
		}
	}

	// Say where the referenced files that aren't in the changelist are, and how to pull them in.
	if (Settings->bHintDependenciesOnSubmit)
	{
		TArray<FChangelistFile> Files;
		for (const FSourceControlStateRef& FileState : State->GetFilesStates())
		{
			Files.Add(ChangeDescriptionGenerator::MakeFile(FileState));
		}
		const FString Name = State->GetDisplayText().ToString();
		const TArray<FMissingDependency> Dependencies = ChangeDescriptionGenerator::FindMissingDependencies(
			Files, Name, ChangeDescriptionGenerator::GetCachedChangelists(), true, false);

		int32 Required = 0;
		for (const FMissingDependency& Dependency : Dependencies)
		{
			if (!Dependency.bRequired)
			{
				continue;
			}
			++Required;
			OutWarnings.Add(FText::Format(LOCTEXT("SubmitDependency", "{0} (referenced by {1}): {2}."),
				FText::FromString(Dependency.File.GetListName(true)), FText::FromString(Dependency.ReferencedBy), Dependency.GetLocationText()));
		}
		if (Required > 0)
		{
			OutWarnings.Add(FText::Format(LOCTEXT("SubmitDependencyFix", "To submit, cancel and use Tools > Change Description Generator > Gather Missing Dependencies to pull {0} {0}|plural(one=it,other=them) into changelist {1}."),
				FText::AsNumber(Required), FText::FromString(Name)));
		}
	}
}

#undef LOCTEXT_NAMESPACE
