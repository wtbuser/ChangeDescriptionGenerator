#include "ChangelistSuggestions.h"

#include "ChangeDescriptionGeneratorHistory.h"
#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameMapsSettings.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Settings/ProjectPackagingSettings.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"

void UChangeDescriptionGeneratorHistory::AddRecent(TArray<FString>& List, const FString& Item)
{
	const FString Trimmed = Item.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		return;
	}
	if (List.Num() > 0 && List[0] == Trimmed)
	{
		return;
	}

	List.Remove(Trimmed);
	List.Insert(Trimmed, 0);
	const int32 MaxItems = FMath::Max(1, GetDefault<UChangeDescriptionGeneratorSettings>()->MaxRecentItems);
	if (List.Num() > MaxItems)
	{
		List.SetNum(MaxItems);
	}
	SaveConfig();
}

namespace ChangelistSuggestionsPrivate
{
	static UChangeDescriptionGeneratorHistory* GetHistory()
	{
		return GetMutableDefault<UChangeDescriptionGeneratorHistory>();
	}

	static bool IsUserPackage(const FString& PackageName)
	{
		return !PackageName.IsEmpty()
			&& !PackageName.StartsWith(TEXT("/Temp/"))
			&& !PackageName.StartsWith(TEXT("/Engine/Transient"))
			&& !PackageName.StartsWith(TEXT("/Script/"))
			&& !PackageName.Contains(TEXT("/__ExternalActors__/"))
			&& !PackageName.Contains(TEXT("/__ExternalObjects__/"));
	}

	static void AddLevel(TArray<FString>& Levels, FString Name)
	{
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty())
		{
			return;
		}
		if (!FPackageName::IsValidLongPackageName(Name))
		{
			// Object path (/Game/Maps/Arena.Arena), or a file name.
			FString Converted;
			if (Name.StartsWith(TEXT("/")))
			{
				Converted = FPackageName::ObjectPathToPackageName(Name);
			}
			else if (!FPackageName::TryConvertFilenameToLongPackageName(Name, Converted))
			{
				Converted = TEXT("/Game/") + FPaths::GetBaseFilename(Name, false);
			}
			Name = Converted;
		}
		if (FPackageName::IsValidLongPackageName(Name))
		{
			Levels.AddUnique(Name);
		}
	}
}

FChangelistSuggestions::FChangelistSuggestions()
{
	PackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddRaw(this, &FChangelistSuggestions::HandlePackageSaved);
	MapOpenedHandle = FEditorDelegates::OnMapOpened.AddRaw(this, &FChangelistSuggestions::HandleMapOpened);

	if (GEditor)
	{
		if (UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditorSubsystem = Subsystem;
			AssetOpenedHandle = Subsystem->OnAssetOpenedInEditor().AddRaw(this, &FChangelistSuggestions::HandleAssetOpened);
		}
	}
}

FChangelistSuggestions::~FChangelistSuggestions()
{
	UPackage::PackageSavedWithContextEvent.Remove(PackageSavedHandle);
	FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
	if (UAssetEditorSubsystem* Subsystem = AssetEditorSubsystem.Get())
	{
		Subsystem->OnAssetOpenedInEditor().Remove(AssetOpenedHandle);
	}
}

void FChangelistSuggestions::HandlePackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext SaveContext)
{
	if (!Package || IsRunningCommandlet() || SaveContext.IsProceduralSave() || (SaveContext.GetSaveFlags() & SAVE_FromAutosave) != 0)
	{
		return;
	}

	const FString PackageName = Package->GetName();
	if (!ChangelistSuggestionsPrivate::IsUserPackage(PackageName))
	{
		return;
	}

	UChangeDescriptionGeneratorHistory* History = ChangelistSuggestionsPrivate::GetHistory();
	History->AddRecent(History->RecentSavedPackages, PackageName);
	if (UWorld::FindWorldInPackage(Package))
	{
		History->AddRecent(History->RecentLevels, PackageName);
	}
}

void FChangelistSuggestions::HandleMapOpened(const FString& Filename, bool bAsTemplate)
{
	FString PackageName;
	if (!bAsTemplate && FPackageName::TryConvertFilenameToLongPackageName(Filename, PackageName) && ChangelistSuggestionsPrivate::IsUserPackage(PackageName))
	{
		UChangeDescriptionGeneratorHistory* History = ChangelistSuggestionsPrivate::GetHistory();
		History->AddRecent(History->RecentLevels, PackageName);
	}
}

void FChangelistSuggestions::HandleAssetOpened(UObject* Asset, IAssetEditorInstance* Editor)
{
	if (!Asset || Asset->IsA<UWorld>())
	{
		return;
	}
	const UPackage* Package = Asset->GetOutermost();
	const FString PackageName = Package ? Package->GetName() : FString();
	if (ChangelistSuggestionsPrivate::IsUserPackage(PackageName))
	{
		UChangeDescriptionGeneratorHistory* History = ChangelistSuggestionsPrivate::GetHistory();
		History->AddRecent(History->RecentAssets, PackageName);
	}
}

TArray<FChangelistSuggestion> FChangelistSuggestions::MakePackageSuggestions(const TArray<FString>& PackageNames, const FString& Section)
{
	TArray<FChangelistSuggestion> Result;
	for (const FString& PackageName : PackageNames)
	{
		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		const FString ShortName = FPackageName::GetShortName(PackageName);
		Suggestion.Label = ShortName;
		Suggestion.Tooltip = PackageName;
		Suggestion.InsertText = ShortName + TEXT(" ");
		Suggestion.AltInsertText = PackageName + TEXT(" ");
		Suggestion.Section = Section;
	}
	return Result;
}

TArray<FChangelistSuggestion> FChangelistSuggestions::GetRecentFiles() const
{
	return MakePackageSuggestions(ChangelistSuggestionsPrivate::GetHistory()->RecentSavedPackages, TEXT("Recently saved"));
}

TArray<FChangelistSuggestion> FChangelistSuggestions::GetRecentAssets() const
{
	return MakePackageSuggestions(ChangelistSuggestionsPrivate::GetHistory()->RecentAssets, TEXT("Recently opened"));
}

TArray<FChangelistSuggestion> FChangelistSuggestions::GetRecentLevels() const
{
	TArray<FChangelistSuggestion> Result;

	// The levels open right now come first.
	TArray<FString> OpenLevels;
	if (GEditor)
	{
		if (const UWorld* World = GEditor->GetEditorWorldContext().World())
		{
			for (const ULevel* Level : World->GetLevels())
			{
				if (Level && Level->GetOutermost())
				{
					const FString Name = Level->GetOutermost()->GetName();
					if (ChangelistSuggestionsPrivate::IsUserPackage(Name))
					{
						OpenLevels.AddUnique(Name);
					}
				}
			}
		}
	}
	Result.Append(MakePackageSuggestions(OpenLevels, TEXT("Open now")));

	TArray<FString> Recent = ChangelistSuggestionsPrivate::GetHistory()->RecentLevels;
	Recent.RemoveAll([&OpenLevels](const FString& Name) { return OpenLevels.Contains(Name); });
	Result.Append(MakePackageSuggestions(Recent, TEXT("Recently opened or saved")));
	return Result;
}

TArray<FChangelistSuggestion> FChangelistSuggestions::GetShippingLevels() const
{
	const UChangeDescriptionGeneratorProjectSettings* Settings = GetDefault<UChangeDescriptionGeneratorProjectSettings>();

	TArray<FString> ProjectLevels;
	for (const FSoftObjectPath& Level : Settings->ShippingLevels)
	{
		if (Level.IsValid())
		{
			ChangelistSuggestionsPrivate::AddLevel(ProjectLevels, Level.GetLongPackageName());
		}
	}

	TArray<FString> PackagedLevels;
	if (Settings->bIncludePackagingMaps)
	{
		ChangelistSuggestionsPrivate::AddLevel(PackagedLevels, UGameMapsSettings::GetGameDefaultMap());
		for (const FFilePath& Map : GetDefault<UProjectPackagingSettings>()->MapsToCook)
		{
			ChangelistSuggestionsPrivate::AddLevel(PackagedLevels, Map.FilePath);
		}
		PackagedLevels.RemoveAll([&ProjectLevels](const FString& Name) { return ProjectLevels.Contains(Name); });
	}

	TArray<FChangelistSuggestion> Result = MakePackageSuggestions(ProjectLevels, TEXT("Shipping levels"));
	Result.Append(MakePackageSuggestions(PackagedLevels, TEXT("Packaged maps")));
	return Result;
}

TArray<FChangelistSuggestion> FChangelistSuggestions::GetRecentDescriptions() const
{
	TArray<FChangelistSuggestion> Result;
	for (const FString& Description : ChangelistSuggestionsPrivate::GetHistory()->RecentDescriptions)
	{
		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		Suggestion.Label = ChangeDescriptionGenerator::FirstLine(Description, 90);
		Suggestion.Tooltip = Description;
		Suggestion.InsertText = Description;
		Suggestion.AltInsertText = ChangeDescriptionGenerator::FirstLine(Description, MAX_int32);
	}
	return Result;
}

void FChangelistSuggestions::AddRecentDescription(const FString& Description)
{
	UChangeDescriptionGeneratorHistory* History = ChangelistSuggestionsPrivate::GetHistory();
	History->AddRecent(History->RecentDescriptions, Description);
}

FString FChangelistSuggestions::SummarizeFiles(const TArray<FChangelistFile>& Files)
{
	auto Join = [](const TArray<FString>& Names) -> FString
	{
		constexpr int32 MaxNames = 4;
		TArray<FString> Shown;
		for (int32 Index = 0; Index < Names.Num() && Index < MaxNames; ++Index)
		{
			Shown.Add(Names[Index]);
		}
		FString Result = FString::Join(Shown, TEXT(", "));
		if (Names.Num() > MaxNames)
		{
			Result += FString::Printf(TEXT(" and %d more"), Names.Num() - MaxNames);
		}
		return Result;
	};

	// World Partition actors: one file per actor, so count them per level instead of listing hashed names.
	struct FActorCounts
	{
		int32 Edited = 0;
		int32 Added = 0;
		int32 Deleted = 0;
	};
	TMap<FString, FActorCounts> ActorsByLevel;

	TArray<FString> Added, Updated, Deleted;
	for (const FChangelistFile& File : Files)
	{
		if (File.bIsExternalActor)
		{
			FActorCounts& Counts = ActorsByLevel.FindOrAdd(File.GetLevelName());
			switch (File.Kind)
			{
			case EChangelistFileKind::Added:   ++Counts.Added; break;
			case EChangelistFileKind::Deleted: ++Counts.Deleted; break;
			default:                           ++Counts.Edited; break;
			}
			continue;
		}
		switch (File.Kind)
		{
		case EChangelistFileKind::Added:   Added.AddUnique(File.ShortName); break;
		case EChangelistFileKind::Deleted: Deleted.AddUnique(File.ShortName); break;
		default:                           Updated.AddUnique(File.ShortName); break;
		}
	}

	TArray<FString> Parts;
	if (Updated.Num() > 0)
	{
		Parts.Add(TEXT("Updated ") + Join(Updated));
	}
	if (Added.Num() > 0)
	{
		Parts.Add(TEXT("Added ") + Join(Added));
	}
	if (Deleted.Num() > 0)
	{
		Parts.Add(TEXT("Deleted ") + Join(Deleted));
	}
	for (const TPair<FString, FActorCounts>& Level : ActorsByLevel)
	{
		auto Count = [](int32 Num, const TCHAR* Verb) -> FString
		{
			return Num > 0 ? FString::Printf(TEXT("%d %s %s"), Num, Num == 1 ? TEXT("actor") : TEXT("actors"), Verb) : FString();
		};
		TArray<FString> Counts;
		for (const FString& Text : { Count(Level.Value.Edited, TEXT("edited")), Count(Level.Value.Added, TEXT("added")), Count(Level.Value.Deleted, TEXT("deleted")) })
		{
			if (!Text.IsEmpty())
			{
				Counts.Add(Text);
			}
		}
		Parts.Add(FString::Printf(TEXT("%s: %s"), *Level.Key, *FString::Join(Counts, TEXT(", "))));
	}
	return Parts.Num() > 0 ? FString::Join(Parts, TEXT(". ")) + TEXT(".") : FString();
}

TArray<FChangelistSuggestion> FChangelistSuggestions::GetFileSuggestions(const TArray<FChangelistFile>& Files)
{
	TArray<FChangelistSuggestion> Result;
	if (Files.Num() == 0)
	{
		return Result;
	}

	const FString Summary = SummarizeFiles(Files);
	{
		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		Suggestion.Label = ChangeDescriptionGenerator::FirstLine(Summary, 90);
		Suggestion.Tooltip = Summary;
		Suggestion.InsertText = Summary + TEXT(" ");
		Suggestion.Section = TEXT("Summary");
	}
	{
		TArray<FString> Lines;
		for (const FChangelistFile& File : Files)
		{
			Lines.Add(FString::Printf(TEXT("- %s %s"), *ChangeDescriptionGenerator::GetKindText(File.Kind).ToString(), *File.DisplayName));
		}
		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		Suggestion.Label = FString::Printf(TEXT("File list (%d)"), Files.Num());
		Suggestion.Tooltip = FString::Join(Lines, TEXT("\n"));
		Suggestion.InsertText = TEXT("\n") + Suggestion.Tooltip + TEXT("\n");
		Suggestion.Section = TEXT("Summary");
	}

	// Assets and other files first, then World Partition actors under their level, by label.
	TArray<const FChangelistFile*> Sorted;
	for (const FChangelistFile& File : Files)
	{
		Sorted.Add(&File);
	}
	Sorted.StableSort([](const FChangelistFile& A, const FChangelistFile& B)
	{
		if (A.bIsExternalActor != B.bIsExternalActor)
		{
			return !A.bIsExternalActor;
		}
		if (A.bIsExternalActor && A.LevelPackageName != B.LevelPackageName)
		{
			return A.LevelPackageName < B.LevelPackageName;
		}
		return A.GetFriendlyName() < B.GetFriendlyName();
	});

	for (const FChangelistFile* File : Sorted)
	{
		const FString Kind = ChangeDescriptionGenerator::GetKindText(File->Kind).ToString();
		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		// "58E3PLY8JFYHUCC81NRKQ2 (BP_Door_12) - Add" for an actor, "SM_Rock - Edit" otherwise.
		Suggestion.Label = FString::Printf(TEXT("%s - %s"), *File->GetListName(false), *Kind);
		Suggestion.Tooltip = File->PackageName.IsEmpty() ? File->DisplayName : File->DisplayName + TEXT("\n") + File->PackageName;
		Suggestion.InsertText = File->GetFriendlyName() + TEXT(" ");
		Suggestion.AltInsertText = (File->PackageName.IsEmpty() ? File->DisplayName : File->PackageName) + TEXT(" ");
		Suggestion.Section = File->bIsExternalActor
			? FString::Printf(TEXT("%s actors"), File->GetLevelName().IsEmpty() ? TEXT("World Partition") : *File->GetLevelName())
			: FString(TEXT("Files"));
	}
	return Result;
}

TArray<FChangelistSuggestion> FChangelistSuggestions::GetCategorySuggestions(const FChangeDescriptionGeneratorCategory& Category)
{
	FString Format = Category.InsertFormat.IsEmpty() ? FString(TEXT("{0} ")) : Category.InsertFormat;
	// Allow "\n" typed in the settings panel.
	Format.ReplaceInline(TEXT("\\n"), TEXT("\n"));

	TArray<FChangelistSuggestion> Result;
	for (const FString& Entry : Category.Entries)
	{
		if (Entry.TrimStartAndEnd().IsEmpty())
		{
			continue;
		}
		FStringFormatOrderedArguments Arguments;
		Arguments.Add(FStringFormatArg(Entry));

		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		Suggestion.Label = Entry;
		Suggestion.InsertText = FString::Format(*Format, Arguments);
		Suggestion.Tooltip = Suggestion.InsertText.TrimStartAndEnd();
	}
	return Result;
}
