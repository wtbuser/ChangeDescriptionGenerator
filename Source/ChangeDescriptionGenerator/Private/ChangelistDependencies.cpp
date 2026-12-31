#include "ChangelistDependencies.h"

#include "ChangelistOperations.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SourceControlOperations.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

FText FMissingDependency::GetLocationText() const
{
	switch (Problem)
	{
	case EDependencyProblem::NotInSourceControl:
		return LOCTEXT("DependencyNotControlled", "Not in source control: will be marked for add");
	case EDependencyProblem::AddedElsewhere:
	case EDependencyProblem::ModifiedElsewhere:
	{
		const FText What = Problem == EDependencyProblem::AddedElsewhere ? LOCTEXT("DependencyAdded", "Marked for add") : LOCTEXT("DependencyModified", "Checked out");
		if (ChangelistName.Equals(TEXT("Default"), ESearchCase::IgnoreCase))
		{
			return FText::Format(LOCTEXT("DependencyInDefault", "{0} in the default changelist"), What);
		}
		const FString FirstLine = ChangeDescriptionGenerator::FirstLine(ChangelistDescription, 50);
		return FirstLine.IsEmpty()
			? FText::Format(LOCTEXT("DependencyInChangelist", "{0} in changelist {1}"), What, FText::FromString(ChangelistName))
			: FText::Format(LOCTEXT("DependencyInChangelistDescribed", "{0} in changelist {1} - {2}"), What, FText::FromString(ChangelistName), FText::FromString(FirstLine));
	}
	default:
		return FText::GetEmpty();
	}
}

namespace ChangeDescriptionGenerator
{
	namespace DependenciesPrivate
	{
		/** Stop following references after this many packages, so a huge reference graph can't stall the editor. */
		static constexpr int32 MaxVisitedPackages = 5000;

		static bool IsProjectPackage(const FString& PackageName)
		{
			return FPackageName::IsValidLongPackageName(PackageName)
				&& !PackageName.StartsWith(TEXT("/Script/"))
				&& !PackageName.StartsWith(TEXT("/Engine/"))
				&& !PackageName.StartsWith(TEXT("/Temp/"))
				&& !PackageName.StartsWith(TEXT("/Memory/"));
		}

		struct FCandidate
		{
			FString PackageName;
			FString Filename;
			FString ReferencedBy;
			bool bSoft = false;
		};
	}

	TArray<FMissingDependency> FindMissingDependencies(const TArray<FChangelistFile>& Files, const FString& TargetName,
		const TArray<FPendingChangelistInfo>& Changelists, bool bUpdateStatus, bool bIncludeSoft)
	{
		using namespace DependenciesPrivate;
		TArray<FMissingDependency> Result;

		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (!AssetRegistry || !IsChangelistProviderReady())
		{
			return Result;
		}
		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		const FString ProjectDirectory = NormalizeFilename(FPaths::ProjectDir()) + TEXT("/");

		// Where each pending file is.
		TMap<FString, const FPendingChangelistInfo*> ChangelistByFile;
		for (const FPendingChangelistInfo& Changelist : Changelists)
		{
			for (const FChangelistFile& File : Changelist.Files)
			{
				ChangelistByFile.Add(File.Filename, &Changelist);
			}
		}

		// Everything already in (or going into) the target changelist is fine, and its references are what we follow.
		TSet<FString> InTarget;
		TSet<FName> Visited;
		TArray<TPair<FName, FString>> Frontier;
		auto AddToTarget = [&](const FChangelistFile& File)
		{
			InTarget.Add(File.Filename);
			if (!File.PackageName.IsEmpty() && File.Kind != EChangelistFileKind::Deleted)
			{
				const FName Package(*File.PackageName);
				if (!Visited.Contains(Package))
				{
					Visited.Add(Package);
					Frontier.Emplace(Package, File.GetFriendlyName());
				}
			}
		};
		for (const FChangelistFile& File : Files)
		{
			AddToTarget(File);
		}
		for (const FPendingChangelistInfo& Changelist : Changelists)
		{
			if (Changelist.Name == TargetName)
			{
				for (const FChangelistFile& File : Changelist.Files)
				{
					AddToTarget(File);
				}
			}
		}

		while (Frontier.Num() > 0 && Visited.Num() < MaxVisitedPackages)
		{
			// The next layer of references.
			TArray<FCandidate> Candidates;
			for (const TPair<FName, FString>& Referencer : Frontier)
			{
				TArray<FName> Hard;
				AssetRegistry->GetDependencies(Referencer.Key, Hard, UE::AssetRegistry::EDependencyCategory::Package,
					UE::AssetRegistry::FDependencyQuery(UE::AssetRegistry::EDependencyQuery::Hard));
				TArray<FName> All;
				if (bIncludeSoft)
				{
					AssetRegistry->GetDependencies(Referencer.Key, All, UE::AssetRegistry::EDependencyCategory::Package);
				}

				auto Consider = [&](const FName Dependency, bool bSoft)
				{
					if (Visited.Contains(Dependency))
					{
						return;
					}
					Visited.Add(Dependency);
					const FString PackageName = Dependency.ToString();
					FString Filename;
					if (!IsProjectPackage(PackageName) || !FPackageName::DoesPackageExist(PackageName, &Filename))
					{
						return;
					}
					Filename = NormalizeFilename(Filename);
					// Engine and engine-plugin content isn't in the project's workspace.
					if (!Filename.StartsWith(ProjectDirectory, ESearchCase::IgnoreCase) || InTarget.Contains(Filename))
					{
						return;
					}
					Candidates.Add({ PackageName, Filename, Referencer.Value, bSoft });
				};
				for (const FName Dependency : Hard)
				{
					Consider(Dependency, false);
				}
				for (const FName Dependency : All)
				{
					Consider(Dependency, true);
				}
			}
			Frontier.Reset();
			if (Candidates.Num() == 0)
			{
				break;
			}

			if (bUpdateStatus)
			{
				TArray<FString> Filenames;
				for (const FCandidate& Candidate : Candidates)
				{
					Filenames.Add(Candidate.Filename);
				}
				Provider.Execute(ISourceControlOperation::Create<FUpdateStatus>(), Filenames, EConcurrency::Synchronous);
			}

			for (const FCandidate& Candidate : Candidates)
			{
				const FSourceControlStatePtr State = Provider.GetState(Candidate.Filename, EStateCacheUsage::Use);
				if (!State.IsValid() || State->IsUnknown() || State->IsDeleted() || State->IsIgnored())
				{
					continue;
				}

				FMissingDependency Dependency;
				const FPendingChangelistInfo* Where = ChangelistByFile.FindRef(Candidate.Filename);
				if (State->IsAdded())
				{
					Dependency.Problem = EDependencyProblem::AddedElsewhere;
				}
				else if (State->IsCheckedOut() || State->IsModified())
				{
					Dependency.Problem = EDependencyProblem::ModifiedElsewhere;
				}
				else if (!State->IsSourceControlled() && State->CanAdd())
				{
					Dependency.Problem = EDependencyProblem::NotInSourceControl;
				}
				else
				{
					// In the depot and unchanged: nothing to do.
					continue;
				}

				Dependency.File = MakeFile(State.ToSharedRef());
				Dependency.bSoftReference = Candidate.bSoft;
				Dependency.bRequired = !Candidate.bSoft && Dependency.Problem != EDependencyProblem::ModifiedElsewhere;
				Dependency.ReferencedBy = Candidate.ReferencedBy;
				if (Where)
				{
					Dependency.ChangelistName = Where->Name;
					Dependency.ChangelistDescription = Where->Description;
				}
				else if (Dependency.Problem != EDependencyProblem::NotInSourceControl)
				{
					Dependency.ChangelistName = TEXT("Default");
				}

				// What a missing asset references must be submitted too: follow it.
				if (Dependency.Problem != EDependencyProblem::ModifiedElsewhere && !Candidate.bSoft)
				{
					Frontier.Emplace(FName(*Candidate.PackageName), Dependency.File.GetFriendlyName());
				}
				Result.Add(MoveTemp(Dependency));
			}
		}

		// Required first, then by where they are and name.
		Result.StableSort([](const FMissingDependency& A, const FMissingDependency& B)
		{
			if (A.bRequired != B.bRequired)
			{
				return A.bRequired;
			}
			if (A.Problem != B.Problem)
			{
				return A.Problem < B.Problem;
			}
			return A.File.GetFriendlyName() < B.File.GetFriendlyName();
		});
		return Result;
	}

	bool PullDependencies(const FSourceControlChangelistPtr& Target, const TArray<FMissingDependency>& Dependencies, FText& OutError)
	{
		if (!IsChangelistProviderReady() || !Target.IsValid())
		{
			OutError = LOCTEXT("PullNoTarget", "The changelist is not available.");
			return false;
		}

		TArray<FString> ToAdd;
		TArray<FString> ToMove;
		for (const FMissingDependency& Dependency : Dependencies)
		{
			if (Dependency.Problem == EDependencyProblem::NotInSourceControl)
			{
				ToAdd.Add(Dependency.File.Filename);
			}
			ToMove.Add(Dependency.File.Filename);
		}

		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		if (ToAdd.Num() > 0)
		{
			TSharedRef<FMarkForAdd, ESPMode::ThreadSafe> Operation = ISourceControlOperation::Create<FMarkForAdd>();
			if (Provider.Execute(Operation, ToAdd, EConcurrency::Synchronous) != ECommandResult::Succeeded)
			{
				OutError = Operation->GetResultInfo().ErrorMessages.Num() > 0
					? Operation->GetResultInfo().ErrorMessages[0]
					: LOCTEXT("MarkForAddFailed", "Source control could not mark the files for add.");
				return false;
			}
		}
		return MoveFiles(Target, ToMove, OutError);
	}
}

#undef LOCTEXT_NAMESPACE
