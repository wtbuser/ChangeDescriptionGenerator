#pragma once

#include "CoreMinimal.h"
#include "ISourceControlModule.h"

/**
 * Adds the description checks (Project Settings > Change Description Generator > Description Checks) as warnings to the editor's
 * pre-submit validation, which the Submit dialog shows. Off unless the project turns the checks on.
 *
 * Source control has a single pre-submit validation slot, normally used by the Data Validation plugin. This wraps
 * whatever is registered there and calls it first. It registers once, after every plugin has loaded, so plugins that
 * wrap the slot the same way (Level Diff does) chain instead of wrapping each other in a loop.
 */
class FChangelistSubmitCheck : public TSharedFromThis<FChangelistSubmitCheck>
{
public:
	void Initialize();
	void Shutdown();

private:
	void Register();
	void Validate(FSourceControlChangelistPtr Changelist, EDataValidationResult& OutResult, TArray<FText>& OutErrors, TArray<FText>& OutWarnings);

	FSourceControlPreSubmitDataValidationDelegate PreviousValidation;
	FDelegateHandle RegisteredHandle;
	FDelegateHandle InitCompleteHandle;
	bool bRegistered = false;
	bool bValidating = false;
};
