#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IAssetEditorInstance;
class UAssetEditorSubsystem;
class UPackage;
struct FChangeDescriptionGeneratorCategory;

/** Records what the user works on, and turns it into suggestions for the smart buttons. */
class FChangelistSuggestions
{
public:
	FChangelistSuggestions();
	~FChangelistSuggestions();

	TArray<FChangelistSuggestion> GetRecentFiles() const;
	TArray<FChangelistSuggestion> GetRecentAssets() const;
	TArray<FChangelistSuggestion> GetRecentLevels() const;
	TArray<FChangelistSuggestion> GetShippingLevels() const;
	TArray<FChangelistSuggestion> GetRecentDescriptions() const;

	void AddRecentDescription(const FString& Description);

	/** A one-line summary of the files, then one entry per file. */
	static TArray<FChangelistSuggestion> GetFileSuggestions(const TArray<FChangelistFile>& Files);

	/** "Updated SM_Rock, T_Rock_D. Added BP_Door." */
	static FString SummarizeFiles(const TArray<FChangelistFile>& Files);

	static TArray<FChangelistSuggestion> GetCategorySuggestions(const FChangeDescriptionGeneratorCategory& Category);

private:
	void HandlePackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext SaveContext);
	void HandleMapOpened(const FString& Filename, bool bAsTemplate);
	void HandleAssetOpened(UObject* Asset, IAssetEditorInstance* Editor);

	static TArray<FChangelistSuggestion> MakePackageSuggestions(const TArray<FString>& PackageNames, const FString& Section);

	FDelegateHandle PackageSavedHandle;
	FDelegateHandle MapOpenedHandle;
	FDelegateHandle AssetOpenedHandle;
	TWeakObjectPtr<UAssetEditorSubsystem> AssetEditorSubsystem;
};
