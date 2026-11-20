#include "ChangelistSubmitCheck.h"

#include "ChangeDescriptionGeneratorSettings.h"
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
	// The default changelist has no description until the Submit dialog asks for one: nothing to check yet.
	if (!Settings->bCheckDescriptions || !Settings->bCheckOnSubmit || !Changelist.IsValid() || Changelist->IsDefault())
	{
		return;
	}

	const FSourceControlChangelistStatePtr State = ISourceControlModule::Get().GetProvider().GetState(Changelist.ToSharedRef(), EStateCacheUsage::Use);
	if (!State.IsValid())
	{
		return;
	}

	// Warnings only: the decision to submit stays with the user.
	for (const FText& Warning : ChangeDescriptionGenerator::CheckDescription(State->GetDescriptionText().ToString()))
	{
		OutWarnings.Add(FText::Format(LOCTEXT("SubmitWarning", "Changelist {0} description: {1}"), State->GetDisplayText(), Warning));
	}
}

#undef LOCTEXT_NAMESPACE
