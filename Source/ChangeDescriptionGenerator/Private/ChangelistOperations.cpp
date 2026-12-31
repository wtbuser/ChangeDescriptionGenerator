#include "ChangelistOperations.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "GameFramework/Actor.h"
#include "ISourceControlChangelistState.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Misc/Paths.h"
#include "SourceControlOperations.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

FString FChangelistFile::GetLevelName() const
{
	return LevelPackageName.IsEmpty() ? FString() : FPackageName::GetShortName(LevelPackageName);
}

FString FChangelistFile::GetListName(bool bWithLevel) const
{
	if (!bIsExternalActor)
	{
		return ShortName;
	}
	const FString Level = GetLevelName();
	if (bWithLevel && !Level.IsEmpty())
	{
		return FString::Printf(TEXT("%s (%s, %s)"), *ShortName, *ActorLabel, *Level);
	}
	return FString::Printf(TEXT("%s (%s)"), *ShortName, *ActorLabel);
}

FString FPendingChangelistInfo::GetLabel() const
{
	const FString FirstLine = ChangeDescriptionGenerator::FirstLine(Description, 70);
	return FirstLine.IsEmpty() ? Name : FString::Printf(TEXT("%s - %s"), *Name, *FirstLine);
}

namespace ChangeDescriptionGenerator
{
	bool IsChangelistProviderReady()
	{
		if (!FModuleManager::Get().IsModuleLoaded("SourceControl"))
		{
			return false;
		}
		ISourceControlModule& SourceControl = ISourceControlModule::Get();
		if (!SourceControl.IsEnabled())
		{
			return false;
		}
		ISourceControlProvider& Provider = SourceControl.GetProvider();
		return Provider.IsAvailable() && Provider.UsesChangelists();
	}

	FString NormalizeFilename(const FString& Filename)
	{
		FString Result = FPaths::ConvertRelativePathToFull(Filename);
		FPaths::NormalizeFilename(Result);
		return Result;
	}

	bool IsInProject(const FString& Filename)
	{
		// ProjectDir ends with a slash already; make sure there is exactly one.
		FString ProjectDirectory = NormalizeFilename(FPaths::ProjectDir());
		ProjectDirectory.RemoveFromEnd(TEXT("/"));
		ProjectDirectory += TEXT("/");
		return NormalizeFilename(Filename).StartsWith(ProjectDirectory, ESearchCase::IgnoreCase);
	}

	bool IsPending(const ISourceControlState& State)
	{
		return State.IsCheckedOut() || State.IsAdded() || State.IsDeleted();
	}

	/** "/Game/__ExternalActors__/Maps/Arena/A/BC/DEF123" -> "/Game/Maps/Arena". */
	bool GetExternalPackageLevel(const FString& PackageName, FString& OutLevelPackageName)
	{
		for (const TCHAR* Marker : { TEXT("/__ExternalActors__/"), TEXT("/__ExternalObjects__/") })
		{
			const int32 MarkerPosition = PackageName.Find(Marker, ESearchCase::IgnoreCase);
			if (MarkerPosition == INDEX_NONE)
			{
				continue;
			}
			const FString MountPoint = PackageName.Left(MarkerPosition);
			TArray<FString> Parts;
			PackageName.Mid(MarkerPosition + FCString::Strlen(Marker)).ParseIntoArray(Parts, TEXT("/"));
			// The last three parts are two hash folders and the hashed file name.
			if (Parts.Num() <= 3)
			{
				return false;
			}
			Parts.SetNum(Parts.Num() - 3);
			OutLevelPackageName = MountPoint + TEXT("/") + FString::Join(Parts, TEXT("/"));
			return true;
		}
		return false;
	}

	/** The label of the actor saved in an external actor package: from the loaded actor, else from the asset registry. */
	static FString FindExternalActorLabel(const FString& PackageName)
	{
		if (const UPackage* Package = FindObject<UPackage>(nullptr, *PackageName))
		{
			TArray<UObject*> Objects;
			GetObjectsWithPackage(Package, Objects, false);
			for (const UObject* Object : Objects)
			{
				if (const AActor* Actor = Cast<AActor>(Object))
				{
					return Actor->GetActorLabel();
				}
			}
			for (const UObject* Object : Objects)
			{
				// External objects (not actors): skip the package's own bookkeeping objects.
				if (Object && !Object->IsA<UPackage>() && Object->GetFName() != FName(TEXT("PackageMetaData")))
				{
					return Object->GetName();
				}
			}
		}

		if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
		{
			TArray<FAssetData> Assets;
			AssetRegistry->GetAssetsByPackageName(FName(*PackageName), Assets, true);
			for (const FAssetData& Asset : Assets)
			{
				FString Label;
				if (Asset.GetTagValue(FName(TEXT("ActorLabel")), Label) && !Label.IsEmpty())
				{
					return Label;
				}
				// The object name of an actor that isn't loaded is often generated ("StaticMeshActor_UAID_0EE1..."):
				// its class says more.
				const FString AssetName = Asset.AssetName.ToString();
				if (!AssetName.Contains(TEXT("_UAID_")) && AssetName.Len() <= 64)
				{
					return AssetName;
				}
				const FString ClassName = Asset.AssetClassPath.GetAssetName().ToString();
				return ClassName.IsEmpty() ? AssetName : ClassName;
			}
		}
		return FString();
	}

	FChangelistFile MakeFile(const FSourceControlStateRef& State)
	{
		FChangelistFile File;
		File.Filename = NormalizeFilename(State->GetFilename());

		if (State->IsAdded())
		{
			File.Kind = EChangelistFileKind::Added;
		}
		else if (State->IsDeleted())
		{
			File.Kind = EChangelistFileKind::Deleted;
		}
		else if (State->IsCheckedOut())
		{
			File.Kind = EChangelistFileKind::CheckedOut;
		}

		FString PackageName;
		if (FPackageName::IsPackageFilename(File.Filename) && FPackageName::TryConvertFilenameToLongPackageName(File.Filename, PackageName))
		{
			File.PackageName = PackageName;
			File.DisplayName = PackageName;
			File.ShortName = FPackageName::GetShortName(PackageName);

			FString LevelPackageName;
			const bool bExternal = PackageName.Contains(TEXT("/__ExternalActors__/"), ESearchCase::IgnoreCase)
				|| PackageName.Contains(TEXT("/__ExternalObjects__/"), ESearchCase::IgnoreCase);
			if (bExternal)
			{
				File.bIsExternalActor = true;
				if (GetExternalPackageLevel(PackageName, LevelPackageName))
				{
					File.LevelPackageName = LevelPackageName;
				}
				File.ActorLabel = FindExternalActorLabel(PackageName);
				if (File.ActorLabel.IsEmpty())
				{
					// A deleted actor leaves nothing to read its label from.
					File.ActorLabel = File.Kind == EChangelistFileKind::Deleted ? TEXT("deleted actor") : TEXT("actor not loaded");
				}
				File.DisplayName = File.GetListName(true);
			}
			else if (File.Filename.EndsWith(FPackageName::GetMapPackageExtension(), ESearchCase::IgnoreCase))
			{
				File.LevelPackageName = PackageName;
			}
		}
		else
		{
			FString Relative = File.Filename;
			FPaths::MakePathRelativeTo(Relative, *NormalizeFilename(FPaths::ProjectDir()));
			File.DisplayName = Relative.StartsWith(TEXT("..")) ? File.Filename : Relative;
			File.ShortName = FPaths::GetCleanFilename(File.Filename);
		}
		return File;
	}

	TArray<FPendingChangelistInfo> GetCachedChangelists()
	{
		TArray<FPendingChangelistInfo> Result;
		if (!IsChangelistProviderReady())
		{
			return Result;
		}

		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		for (const FSourceControlChangelistRef& Changelist : Provider.GetChangelists(EStateCacheUsage::Use))
		{
			const FSourceControlChangelistStatePtr State = Provider.GetState(Changelist, EStateCacheUsage::Use);
			if (!State.IsValid())
			{
				continue;
			}

			FPendingChangelistInfo& Info = Result.AddDefaulted_GetRef();
			Info.Changelist = Changelist;
			Info.Name = State->GetDisplayText().ToString();
			Info.Description = State->GetDescriptionText().ToString();
			Info.bIsDefault = Changelist->IsDefault() || Info.Name.Equals(TEXT("Default"), ESearchCase::IgnoreCase);
			for (const FSourceControlStateRef& FileState : State->GetFilesStates())
			{
				Info.Files.Add(MakeFile(FileState));
			}
		}

		Result.Sort([](const FPendingChangelistInfo& A, const FPendingChangelistInfo& B)
		{
			if (A.bIsDefault != B.bIsDefault)
			{
				return A.bIsDefault;
			}
			// Newest (highest number) first: that's usually the one being worked on.
			const int64 NumberA = FCString::Atoi64(*A.Name);
			const int64 NumberB = FCString::Atoi64(*B.Name);
			return NumberA != NumberB ? NumberA > NumberB : A.Name < B.Name;
		});
		return Result;
	}

	void RefreshChangelists(TFunction<void(bool bSuccess)> OnComplete)
	{
		if (!IsChangelistProviderReady())
		{
			OnComplete(false);
			return;
		}

		TSharedRef<FUpdatePendingChangelistsStatus, ESPMode::ThreadSafe> Operation = ISourceControlOperation::Create<FUpdatePendingChangelistsStatus>();
		Operation->SetUpdateAllChangelists(true);
		Operation->SetUpdateFilesStates(true);

		ISourceControlModule::Get().GetProvider().Execute(Operation, EConcurrency::Asynchronous,
			FSourceControlOperationComplete::CreateLambda([OnComplete = MoveTemp(OnComplete)](const FSourceControlOperationRef&, ECommandResult::Type Result)
			{
				OnComplete(Result == ECommandResult::Succeeded);
			}));
	}

	FSourceControlChangelistPtr CreateChangelist(const FString& Description, const TArray<FString>& Files, FText& OutError)
	{
		if (!IsChangelistProviderReady())
		{
			OutError = LOCTEXT("NoProvider", "Source control is not connected, or doesn't use changelists.");
			return nullptr;
		}

		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		TSharedRef<FNewChangelist, ESPMode::ThreadSafe> Operation = ISourceControlOperation::Create<FNewChangelist>();
		Operation->SetDescription(FText::FromString(Description));

		if (Provider.Execute(Operation, Files, EConcurrency::Synchronous) != ECommandResult::Succeeded)
		{
			OutError = Operation->GetResultInfo().ErrorMessages.Num() > 0
				? Operation->GetResultInfo().ErrorMessages[0]
				: LOCTEXT("CreateFailed", "Source control could not create the changelist.");
			return nullptr;
		}

		FSourceControlChangelistPtr NewChangelist = Operation->GetNewChangelist();
		if (!NewChangelist.IsValid())
		{
			OutError = LOCTEXT("CreateNoChangelist", "Source control did not return the new changelist.");
			return nullptr;
		}

		// Some providers only create the changelist; make sure the files end up in it.
		if (Files.Num() > 0 && !MoveFiles(NewChangelist, Files, OutError))
		{
			return nullptr;
		}
		return NewChangelist;
	}

	FString GetChangelistName(const FSourceControlChangelistPtr& Changelist)
	{
		if (!Changelist.IsValid() || !IsChangelistProviderReady())
		{
			return FString();
		}
		const FSourceControlChangelistStatePtr State = ISourceControlModule::Get().GetProvider().GetState(Changelist.ToSharedRef(), EStateCacheUsage::Use);
		return State.IsValid() ? State->GetDisplayText().ToString() : FString();
	}

	bool MoveFiles(const FSourceControlChangelistPtr& Destination, const TArray<FString>& Files, FText& OutError)
	{
		if (Files.Num() == 0)
		{
			return true;
		}
		if (!IsChangelistProviderReady() || !Destination.IsValid())
		{
			OutError = LOCTEXT("NoDestination", "The changelist is not available.");
			return false;
		}

		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		TSharedRef<FMoveToChangelist, ESPMode::ThreadSafe> Operation = ISourceControlOperation::Create<FMoveToChangelist>();
		if (Provider.Execute(Operation, Destination, Files, EConcurrency::Synchronous) != ECommandResult::Succeeded)
		{
			OutError = Operation->GetResultInfo().ErrorMessages.Num() > 0
				? Operation->GetResultInfo().ErrorMessages[0]
				: LOCTEXT("MoveFailed", "Source control could not move the files.");
			return false;
		}
		return true;
	}

	bool EditDescription(const FSourceControlChangelistPtr& Changelist, const FString& Description, FText& OutError)
	{
		if (!IsChangelistProviderReady() || !Changelist.IsValid())
		{
			OutError = LOCTEXT("NoChangelistToEdit", "The changelist is not available.");
			return false;
		}

		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		TSharedRef<FEditChangelist, ESPMode::ThreadSafe> Operation = ISourceControlOperation::Create<FEditChangelist>();
		Operation->SetDescription(FText::FromString(Description));
		if (Provider.Execute(Operation, Changelist, TArray<FString>(), EConcurrency::Synchronous) != ECommandResult::Succeeded)
		{
			OutError = Operation->GetResultInfo().ErrorMessages.Num() > 0
				? Operation->GetResultInfo().ErrorMessages[0]
				: LOCTEXT("EditFailed", "Source control could not change the description.");
			return false;
		}
		return true;
	}

	FString FirstLine(const FString& Text, int32 MaxLength)
	{
		FString Line = Text.TrimStartAndEnd();
		int32 NewLine = INDEX_NONE;
		if (Line.FindChar(TEXT('\n'), NewLine))
		{
			Line.LeftInline(NewLine);
		}
		Line.TrimEndInline();
		if (Line.Len() > MaxLength)
		{
			Line = Line.Left(FMath::Max(MaxLength - 3, 1)) + TEXT("...");
		}
		return Line;
	}

	FString FormatTimeAgo(const FDateTime& UtcTime)
	{
		const FTimespan Age = FDateTime::UtcNow() - UtcTime;
		if (Age.GetTotalMinutes() < 1.0)
		{
			return TEXT("just now");
		}
		if (Age.GetTotalHours() < 1.0)
		{
			return FString::Printf(TEXT("%d min ago"), FMath::FloorToInt(Age.GetTotalMinutes()));
		}
		if (Age.GetTotalDays() < 1.0)
		{
			return FString::Printf(TEXT("%d h ago"), FMath::FloorToInt(Age.GetTotalHours()));
		}
		const int32 Days = FMath::FloorToInt(Age.GetTotalDays());
		return Days == 1 ? FString(TEXT("yesterday")) : FString::Printf(TEXT("%d days ago"), Days);
	}

	FText GetKindText(EChangelistFileKind Kind)
	{
		switch (Kind)
		{
		case EChangelistFileKind::Added:      return LOCTEXT("KindAdded", "Add");
		case EChangelistFileKind::Deleted:    return LOCTEXT("KindDeleted", "Delete");
		case EChangelistFileKind::CheckedOut: return LOCTEXT("KindCheckedOut", "Edit");
		default:                              return LOCTEXT("KindOther", "Other");
		}
	}

	FLinearColor GetKindColor(EChangelistFileKind Kind)
	{
		switch (Kind)
		{
		case EChangelistFileKind::Added:      return FLinearColor(0.30f, 0.85f, 0.30f);
		case EChangelistFileKind::Deleted:    return FLinearColor(0.95f, 0.30f, 0.30f);
		case EChangelistFileKind::CheckedOut: return FLinearColor(0.45f, 0.65f, 1.00f);
		default:                              return FLinearColor(0.60f, 0.60f, 0.60f);
		}
	}
}

#undef LOCTEXT_NAMESPACE
