#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ChangeDescriptionGeneratorHistory.generated.h"

/** What the user worked on recently, kept between editor sessions (EditorPerProjectUserSettings.ini). Newest first. */
UCLASS(Config = EditorPerProjectUserSettings)
class UChangeDescriptionGeneratorHistory : public UObject
{
	GENERATED_BODY()

public:
	/** Package names of assets saved in the editor. */
	UPROPERTY(Config)
	TArray<FString> RecentSavedPackages;

	/** Package names of assets opened in an asset editor. */
	UPROPERTY(Config)
	TArray<FString> RecentAssets;

	/** Package names of levels opened or saved. */
	UPROPERTY(Config)
	TArray<FString> RecentLevels;

	/** Descriptions of the changelists created with the plugin. */
	UPROPERTY(Config)
	TArray<FString> RecentDescriptions;

	/** Moves (or adds) Item to the front of List, trims the list and saves the config. */
	void AddRecent(TArray<FString>& List, const FString& Item);
};
