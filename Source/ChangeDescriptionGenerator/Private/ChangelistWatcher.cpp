#include "ChangelistWatcher.h"

#include "AIActivity.h"
#include "ChangeDescriptionGeneratorModule.h"
#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "ChangelistDependencies.h"
#include "ChangelistRules.h"
#include "SChangelistDependencies.h"
#include "SChangelistPrompt.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

void FChangelistWatcher::Initialize()
{
	ISourceControlModule& SourceControl = ISourceControlModule::Get();
	ProviderChangedHandle = SourceControl.RegisterProviderChanged(
		FSourceControlProviderChanged::FDelegate::CreateSP(this, &FChangelistWatcher::HandleProviderChanged));
	BindProvider(SourceControl.GetProvider());

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FChangelistWatcher::Tick), 0.25f);
}

void FChangelistWatcher::Shutdown()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);

	if (FModuleManager::Get().IsModuleLoaded("SourceControl"))
	{
		ISourceControlModule& SourceControl = ISourceControlModule::Get();
		SourceControl.UnregisterProviderChanged(ProviderChangedHandle);
		if (BoundProvider == &SourceControl.GetProvider())
		{
			UnbindProvider();
		}
	}
	BoundProvider = nullptr;

	if (FSlateApplication::IsInitialized())
	{
		if (TSharedPtr<SChangelistPrompt> Open = Prompt.Pin())
		{
			if (TSharedPtr<SWindow> Window = Open->GetWindow())
			{
				Window->RequestDestroyWindow();
			}
		}
		if (TSharedPtr<SNotificationItem> Notification = ArrivedNotification.Pin())
		{
			Notification->ExpireAndFadeout();
		}
	}
}

void FChangelistWatcher::BindProvider(ISourceControlProvider& Provider)
{
	UnbindProvider();
	BoundProvider = &Provider;
	StateChangedHandle = Provider.RegisterSourceControlStateChanged_Handle(
		FSourceControlStateChanged::FDelegate::CreateSP(this, &FChangelistWatcher::HandleStateChanged));
}

void FChangelistWatcher::UnbindProvider()
{
	if (BoundProvider && StateChangedHandle.IsValid())
	{
		BoundProvider->UnregisterSourceControlStateChanged_Handle(StateChangedHandle);
	}
	StateChangedHandle.Reset();
	BoundProvider = nullptr;
}

void FChangelistWatcher::HandleProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider)
{
	if (BoundProvider == &OldProvider)
	{
		UnbindProvider();
	}
	BindProvider(NewProvider);

	// Start over with the new provider.
	KnownFiles.Reset();
	ArrivedFiles.Reset();
	LatestChangelists.Reset();
	StopAutoSorting();
	bHasBaseline = false;
	NextBaselineAttempt = 0.0;
}

void FChangelistWatcher::HandleStateChanged()
{
	if (CheckDueTime <= 0.0)
	{
		CheckDueTime = FPlatformTime::Seconds() + GetDefault<UChangeDescriptionGeneratorSettings>()->PromptDelay;
	}
}

bool FChangelistWatcher::Tick(float DeltaTime)
{
	if (!ChangeDescriptionGenerator::IsChangelistProviderReady())
	{
		return true;
	}

	const double Now = FPlatformTime::Seconds();
	if (!bHasBaseline)
	{
		// Remember what's already pending, so only files that arrive from now on are asked about.
		if (!bRefreshInFlight && Now >= NextBaselineAttempt)
		{
			NextBaselineAttempt = Now + 15.0;
			StartRefresh(true);
		}
		return true;
	}

	if (CheckDueTime > 0.0 && Now >= CheckDueTime && !bRefreshInFlight)
	{
		CheckDueTime = 0.0;
		if (GetDefault<UChangeDescriptionGeneratorSettings>()->bPromptForDefaultChangelist && HasUnknownPendingFiles())
		{
			StartRefresh(false);
		}
	}

	if (ArrivedFiles.Num() > 0 && CanPromptNow())
	{
		RouteArrivedFiles();
	}
	return true;
}

bool FChangelistWatcher::HasUnknownPendingFiles()
{
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();

	// Forget files that aren't pending anymore (reverted, submitted), so they are caught if they come back.
	for (auto It = KnownFiles.CreateIterator(); It; ++It)
	{
		const FSourceControlStatePtr State = Provider.GetState(*It, EStateCacheUsage::Use);
		if (State.IsValid() && !State->IsUnknown() && !ChangeDescriptionGenerator::IsPending(*State))
		{
			FString PackageName;
			if (FPackageName::TryConvertFilenameToLongPackageName(*It, PackageName))
			{
				FChangeDescriptionGeneratorModule::Get().GetAIActivityLog()->ForgetPackageEdits(PackageName);
			}
			It.RemoveCurrent();
		}
	}

	const TArray<FSourceControlStateRef> Pending = Provider.GetCachedStateByPredicate([](const FSourceControlStateRef& State)
	{
		return ChangeDescriptionGenerator::IsPending(*State);
	});
	for (const FSourceControlStateRef& State : Pending)
	{
		if (!KnownFiles.Contains(ChangeDescriptionGenerator::NormalizeFilename(State->GetFilename())))
		{
			return true;
		}
	}
	return false;
}

bool FChangelistWatcher::ShouldCatch(const FChangelistFile& File) const
{
	const UChangeDescriptionGeneratorSettings* Settings = GetDefault<UChangeDescriptionGeneratorSettings>();
	switch (File.Kind)
	{
	case EChangelistFileKind::Added:
		if (!Settings->bCatchAddedFiles) { return false; }
		break;
	case EChangelistFileKind::Deleted:
		if (!Settings->bCatchDeletedFiles) { return false; }
		break;
	default:
		if (!Settings->bCatchCheckedOutFiles) { return false; }
		break;
	}

	for (const FString& Pattern : Settings->IgnoredFiles)
	{
		if (!Pattern.IsEmpty() && (File.Filename.MatchesWildcard(Pattern) || File.DisplayName.MatchesWildcard(Pattern)))
		{
			return false;
		}
	}
	return true;
}

bool FChangelistWatcher::CanPromptNow() const
{
	if (GetDefault<UChangeDescriptionGeneratorSettings>()->bWaitForPlayInEditorToEnd && GEditor && GEditor->PlayWorld)
	{
		return false;
	}
	// Don't stack on top of a modal dialog (save, check out...): wait until it's closed.
	return FSlateApplication::IsInitialized() && !FSlateApplication::Get().GetActiveModalWindow().IsValid();
}

void FChangelistWatcher::StartRefresh(bool bBaseline)
{
	bRefreshInFlight = true;
	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	ChangeDescriptionGenerator::RefreshChangelists([WeakSelf, bBaseline](bool bSuccess)
	{
		if (TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin())
		{
			This->HandleRefreshComplete(bSuccess, bBaseline);
		}
	});
}

void FChangelistWatcher::HandleRefreshComplete(bool bSuccess, bool bBaseline)
{
	bRefreshInFlight = false;
	if (!bSuccess)
	{
		return;
	}

	LatestChangelists = ChangeDescriptionGenerator::GetCachedChangelists();

	TSet<FString> NewKnownFiles;
	for (const FPendingChangelistInfo& Changelist : LatestChangelists)
	{
		for (const FChangelistFile& File : Changelist.Files)
		{
			NewKnownFiles.Add(File.Filename);

			const bool bArrived = !bBaseline && Changelist.bIsDefault && !KnownFiles.Contains(File.Filename);
			if (bArrived && ShouldCatch(File)
				&& !ArrivedFiles.ContainsByPredicate([&File](const FChangelistFile& Other) { return Other.Filename == File.Filename; }))
			{
				ArrivedFiles.Add(File);
			}
		}
	}
	KnownFiles = MoveTemp(NewKnownFiles);
	bHasBaseline = true;

	if (TSharedPtr<SChangelistPrompt> Open = Prompt.Pin())
	{
		Open->SetChangelists(LatestChangelists);
	}

	if (!PendingDependencyCheck.IsEmpty())
	{
		RunPendingDependencyCheck();
	}
}

void FChangelistWatcher::RequestDependencyCheck(const FString& ChangelistName, bool bOpenWindow)
{
	if (ChangelistName.IsEmpty() || !GetDefault<UChangeDescriptionGeneratorSettings>()->bCheckDependenciesAfterMove)
	{
		return;
	}
	PendingDependencyCheck = ChangelistName;
	bPendingDependencyWindow = bOpenWindow;
	// A new changelist may not be in the refresh that is already running: try once more if it isn't.
	PendingDependencyRetries = 1;
	if (!bRefreshInFlight)
	{
		StartRefresh(false);
	}
}

void FChangelistWatcher::RunPendingDependencyCheck()
{
	const FPendingChangelistInfo* Target = LatestChangelists.FindByPredicate([this](const FPendingChangelistInfo& Info)
	{
		return Info.Name == PendingDependencyCheck;
	});
	if (!Target)
	{
		if (PendingDependencyRetries-- > 0)
		{
			StartRefresh(false);
		}
		else
		{
			PendingDependencyCheck.Reset();
		}
		return;
	}

	const FString Name = PendingDependencyCheck;
	const bool bOpenWindow = bPendingDependencyWindow;
	PendingDependencyCheck.Reset();

	const TArray<FMissingDependency> Dependencies = ChangeDescriptionGenerator::FindMissingDependencies(Target->Files, Name, LatestChangelists, true,
		GetDefault<UChangeDescriptionGeneratorSettings>()->bIncludeSoftReferences);
	int32 Required = 0;
	for (const FMissingDependency& Dependency : Dependencies)
	{
		Required += Dependency.bRequired ? 1 : 0;
	}
	if (Required == 0)
	{
		return;
	}

	if (bOpenWindow)
	{
		ShowDependenciesWindow(Name, &Dependencies);
		return;
	}

	// Auto-sorted files: don't pop a window, offer it.
	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	FNotificationInfo Info(FText::Format(LOCTEXT("DependenciesMissingToast", "Changelist {0} references {1} {1}|plural(one=file,other=files) that wouldn't be submitted with it."),
		FText::FromString(Name), FText::AsNumber(Required)));
	Info.ExpireDuration = 8.f;
	Info.Hyperlink = FSimpleDelegate::CreateLambda([WeakSelf, Name]()
	{
		if (TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin())
		{
			This->ShowDependenciesWindow(Name, nullptr);
		}
	});
	Info.HyperlinkText = LOCTEXT("ReviewDependencies", "Review...");
	FSlateNotificationManager::Get().AddNotification(Info);
}

void FChangelistWatcher::ShowDependenciesWindow(const FString& ChangelistName, const TArray<FMissingDependency>* Dependencies)
{
	// One at a time: replace an open one.
	if (TSharedPtr<SChangelistDependencies> Open = DependenciesWindow.Pin())
	{
		if (TSharedPtr<SWindow> OpenWindow = Open->GetWindow())
		{
			OpenWindow->RequestDestroyWindow();
		}
	}

	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	DependenciesWindow = SChangelistDependencies::OpenWindow(SChangelistDependencies::FArguments()
		.Changelists(LatestChangelists)
		.TargetChangelist(ChangelistName)
		.Dependencies(Dependencies ? *Dependencies : TArray<FMissingDependency>())
		.HasDependencies(Dependencies != nullptr)
		.OnPulled(FSimpleDelegate::CreateLambda([WeakSelf]()
		{
			if (TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin())
			{
				if (!This->bRefreshInFlight)
				{
					This->StartRefresh(false);
				}
			}
		})));
}

void FChangelistWatcher::OpenDependenciesWindow(const FString& ChangelistName)
{
	if (!ChangelistName.IsEmpty())
	{
		LastTargetName = ChangelistName;
	}
	if (!ChangeDescriptionGenerator::IsChangelistProviderReady())
	{
		ShowToast(LOCTEXT("NoChangelistProvider", "Connect to a source control provider that uses changelists (e.g. Perforce) first."), false);
		return;
	}

	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	ChangeDescriptionGenerator::RefreshChangelists([WeakSelf](bool bSuccess)
	{
		TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin();
		if (!This)
		{
			return;
		}
		This->LatestChangelists = ChangeDescriptionGenerator::GetCachedChangelists();
		if (This->LatestChangelists.Num() == 0)
		{
			This->ShowToast(LOCTEXT("NoChangelists", "There is no pending changelist."), false);
			return;
		}
		// The changelist used last, else the first numbered one, else the default one.
		FString Target = This->LastTargetName;
		if (!This->LatestChangelists.ContainsByPredicate([&Target](const FPendingChangelistInfo& Info) { return Info.Name == Target; }))
		{
			const FPendingChangelistInfo* Numbered = This->LatestChangelists.FindByPredicate([](const FPendingChangelistInfo& Info) { return !Info.bIsDefault; });
			Target = Numbered ? Numbered->Name : This->LatestChangelists[0].Name;
		}
		This->ShowDependenciesWindow(Target, nullptr);
	});
}

void FChangelistWatcher::RouteArrivedFiles()
{
	TArray<FChangelistFile> Files = MoveTemp(ArrivedFiles);
	ArrivedFiles.Reset();

	if (AutoSortTarget.IsValid() && MoveToAutoSortTarget(Files))
	{
		return;
	}

	if (TSharedPtr<SChangelistPrompt> Open = Prompt.Pin())
	{
		if (Open->GetMode() == EChangelistPromptMode::EditDescription)
		{
			// Don't mix them into a description edit: ask once that window is closed.
			ArrivedFiles = MoveTemp(Files);
			return;
		}
		Open->AddFiles(Files, true);
		Open->SetChangelists(LatestChangelists);
		if (TSharedPtr<SWindow> Window = Open->GetWindow())
		{
			Window->BringToFront();
		}
		return;
	}

	if (GetDefault<UChangeDescriptionGeneratorSettings>()->PromptStyle == EChangeDescriptionGeneratorPromptStyle::Notification)
	{
		ShowArrivedNotification(Files);
	}
	else
	{
		OpenSortPrompt(Files);
	}
}

bool FChangelistWatcher::MoveToAutoSortTarget(const TArray<FChangelistFile>& Files)
{
	const FPendingChangelistInfo* Target = LatestChangelists.FindByPredicate([this](const FPendingChangelistInfo& Info)
	{
		return !Info.bIsDefault && Info.Name == AutoSortTargetName;
	});
	if (!Target)
	{
		ShowToast(FText::Format(LOCTEXT("AutoSortGone", "Changelist {0} is no longer pending. New files are asked about again."), FText::FromString(AutoSortTargetName)), false);
		StopAutoSorting();
		return false;
	}

	TArray<FString> Filenames;
	for (const FChangelistFile& File : Files)
	{
		Filenames.Add(File.Filename);
	}

	FText Error;
	if (!ChangeDescriptionGenerator::MoveFiles(Target->Changelist, Filenames, Error))
	{
		ShowToast(FText::Format(LOCTEXT("AutoSortFailed", "Could not move the files to changelist {0}: {1}"), FText::FromString(AutoSortTargetName), Error), false);
		return false;
	}

	FNotificationInfo Info(FText::Format(LOCTEXT("AutoSorted", "{0} {0}|plural(one=file,other=files) moved to changelist {1}"),
		FText::AsNumber(Files.Num()), FText::FromString(Target->GetLabel())));
	Info.ExpireDuration = 5.f;
	Info.Hyperlink = FSimpleDelegate::CreateSP(this, &FChangelistWatcher::StopAutoSorting);
	Info.HyperlinkText = LOCTEXT("StopAutoSort", "Stop auto-sorting");
	RequestDependencyCheck(Target->Name, false);
	if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Notification->SetCompletionState(SNotificationItem::CS_Success);
	}
	return true;
}

void FChangelistWatcher::ShowArrivedNotification(const TArray<FChangelistFile>& Files)
{
	for (const FChangelistFile& File : Files)
	{
		if (!NotifiedFiles.ContainsByPredicate([&File](const FChangelistFile& Other) { return Other.Filename == File.Filename; }))
		{
			NotifiedFiles.Add(File);
		}
	}

	const FText Text = FText::Format(LOCTEXT("ArrivedNotification", "{0} {0}|plural(one=file was,other=files were) placed in the default changelist"),
		FText::AsNumber(NotifiedFiles.Num()));
	if (TSharedPtr<SNotificationItem> Existing = ArrivedNotification.Pin())
	{
		Existing->SetText(Text);
		return;
	}

	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	FNotificationInfo Info(Text);
	Info.bFireAndForget = false;
	Info.bUseSuccessFailIcons = false;
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("ChooseChangelist", "Choose Changelist..."),
		LOCTEXT("ChooseChangelistTooltip", "Move the files to an existing or a new changelist."),
		FSimpleDelegate::CreateLambda([WeakSelf]()
		{
			if (TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin())
			{
				if (TSharedPtr<SNotificationItem> Notification = This->ArrivedNotification.Pin())
				{
					Notification->ExpireAndFadeout();
				}
				This->ArrivedNotification.Reset();
				const TArray<FChangelistFile> Pending = MoveTemp(This->NotifiedFiles);
				This->NotifiedFiles.Reset();
				This->OpenSortPrompt(Pending);
			}
		}),
		SNotificationItem::CS_None));
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("LeaveInDefault", "Leave in Default"),
		LOCTEXT("LeaveInDefaultTooltip", "Keep the files in the default changelist."),
		FSimpleDelegate::CreateLambda([WeakSelf]()
		{
			if (TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin())
			{
				if (TSharedPtr<SNotificationItem> Notification = This->ArrivedNotification.Pin())
				{
					Notification->ExpireAndFadeout();
				}
				This->ArrivedNotification.Reset();
				This->NotifiedFiles.Reset();
			}
		}),
		SNotificationItem::CS_None));

	ArrivedNotification = FSlateNotificationManager::Get().AddNotification(Info);
}

void FChangelistWatcher::OpenSortPrompt(const TArray<FChangelistFile>& Files)
{
	const ChangeDescriptionGenerator::FChangelistGuess Guess = ChangeDescriptionGenerator::GuessChangelist(Files, LatestChangelists, LastTargetName);
	const FString Prefix = ChangeDescriptionGenerator::GetDescriptionPrefix(Files);
	const FString Template = GetDefault<UChangeDescriptionGeneratorProjectSettings>()->DescriptionTemplate;
	OpenPrompt(EChangelistPromptMode::SortFiles, Files, true, Guess.Name, Guess.Reason, Prefix.IsEmpty() ? FString() : Prefix + Template);
}

void FChangelistWatcher::OpenPrompt(EChangelistPromptMode Mode, const TArray<FChangelistFile>& Files, bool bFilesChecked,
	const FString& PreferredName, const FString& PreferredReason, const FString& InitialDescription)
{
	if (TSharedPtr<SChangelistPrompt> Open = Prompt.Pin())
	{
		if (Open->GetMode() == EChangelistPromptMode::EditDescription && Mode != EChangelistPromptMode::EditDescription)
		{
			// One window at a time: these files are asked about once the description window is closed.
			for (const FChangelistFile& File : Files)
			{
				if (!ArrivedFiles.ContainsByPredicate([&File](const FChangelistFile& Other) { return Other.Filename == File.Filename; }))
				{
					ArrivedFiles.Add(File);
				}
			}
		}
		else
		{
			Open->AddFiles(Files, bFilesChecked);
		}
		Open->SetChangelists(LatestChangelists);
		if (TSharedPtr<SWindow> Window = Open->GetWindow())
		{
			Window->BringToFront();
		}
		return;
	}

	Prompt = SChangelistPrompt::OpenWindow(SChangelistPrompt::FArguments()
		.Mode(Mode)
		.Files(Files)
		.FilesChecked(bFilesChecked)
		.Changelists(LatestChangelists)
		.PreferredChangelist(PreferredName.IsEmpty() ? LastTargetName : PreferredName)
		.PreferredReason(PreferredReason)
		.InitialDescription(InitialDescription)
		.OnFinished(FOnChangelistPromptFinished::CreateSP(this, &FChangelistWatcher::HandlePromptFinished)));
}

void FChangelistWatcher::HandlePromptFinished(const FChangelistPromptResult& Result)
{
	if (Result.bEdited)
	{
		LastTargetName = Result.TargetName;
		ShowToastWithEditLink(FText::Format(LOCTEXT("DescriptionSaved", "Description of changelist {0} saved."), FText::FromString(Result.TargetName)), Result.TargetName);
	}
	else if (Result.bMoved)
	{
		LastTargetName = Result.TargetName;
		if (Result.bSticky && Result.Target.IsValid())
		{
			AutoSortTarget = Result.Target;
			AutoSortTargetName = Result.TargetName;
			ShowToast(FText::Format(LOCTEXT("AutoSortOn", "New files go to changelist {0} for the rest of the session."), FText::FromString(Result.TargetName)), true);
		}
		else
		{
			ShowToastWithEditLink(FText::Format(LOCTEXT("Moved", "Changelist {0} updated."), FText::FromString(Result.TargetName)), Result.TargetName);
		}
	}

	// Pick up the new changelist and the files' new home, then look for what it references and is missing.
	if (Result.bMoved)
	{
		RequestDependencyCheck(Result.TargetName, true);
	}
	if (!bRefreshInFlight)
	{
		StartRefresh(false);
	}
}

void FChangelistWatcher::OpenNewChangelistWindow()
{
	if (!ChangeDescriptionGenerator::IsChangelistProviderReady())
	{
		ShowToast(LOCTEXT("NoChangelistProvider", "Connect to a source control provider that uses changelists (e.g. Perforce) first."), false);
		return;
	}

	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	ChangeDescriptionGenerator::RefreshChangelists([WeakSelf](bool bSuccess)
	{
		TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin();
		if (!This)
		{
			return;
		}
		This->LatestChangelists = ChangeDescriptionGenerator::GetCachedChangelists();
		TArray<FChangelistFile> DefaultFiles;
		for (const FPendingChangelistInfo& Info : This->LatestChangelists)
		{
			if (Info.bIsDefault)
			{
				DefaultFiles.Append(Info.Files);
			}
		}
		This->OpenPrompt(EChangelistPromptMode::NewChangelist, DefaultFiles, false);
	});
}

void FChangelistWatcher::OpenSortDefaultChangelistWindow()
{
	if (!ChangeDescriptionGenerator::IsChangelistProviderReady())
	{
		ShowToast(LOCTEXT("NoChangelistProvider", "Connect to a source control provider that uses changelists (e.g. Perforce) first."), false);
		return;
	}

	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	ChangeDescriptionGenerator::RefreshChangelists([WeakSelf](bool bSuccess)
	{
		TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin();
		if (!This)
		{
			return;
		}
		This->LatestChangelists = ChangeDescriptionGenerator::GetCachedChangelists();
		TArray<FChangelistFile> DefaultFiles;
		for (const FPendingChangelistInfo& Info : This->LatestChangelists)
		{
			if (Info.bIsDefault)
			{
				DefaultFiles.Append(Info.Files);
			}
		}
		if (DefaultFiles.Num() == 0)
		{
			This->ShowToast(LOCTEXT("DefaultEmpty", "The default changelist is empty."), true);
			return;
		}
		This->OpenSortPrompt(DefaultFiles);
	});
}

void FChangelistWatcher::OpenEditDescriptionWindow(const FString& ChangelistName)
{
	if (!ChangelistName.IsEmpty())
	{
		LastTargetName = ChangelistName;
	}
	if (!ChangeDescriptionGenerator::IsChangelistProviderReady())
	{
		ShowToast(LOCTEXT("NoChangelistProvider", "Connect to a source control provider that uses changelists (e.g. Perforce) first."), false);
		return;
	}

	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	ChangeDescriptionGenerator::RefreshChangelists([WeakSelf](bool bSuccess)
	{
		TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin();
		if (!This)
		{
			return;
		}
		This->LatestChangelists = ChangeDescriptionGenerator::GetCachedChangelists();
		const bool bHasChangelist = This->LatestChangelists.ContainsByPredicate([](const FPendingChangelistInfo& Info) { return !Info.bIsDefault; });
		if (!bHasChangelist)
		{
			This->ShowToast(LOCTEXT("NoPendingChangelist", "There is no pending changelist to edit (only the default one)."), false);
			return;
		}
		This->OpenPrompt(EChangelistPromptMode::EditDescription, TArray<FChangelistFile>(), false, This->LastTargetName);
	});
}

void FChangelistWatcher::StopAutoSorting()
{
	AutoSortTarget.Reset();
	AutoSortTargetName.Reset();
}

void FChangelistWatcher::ShowToastWithEditLink(const FText& Text, const FString& ChangelistName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	TWeakPtr<FChangelistWatcher> WeakSelf = AsShared();
	FNotificationInfo Info(Text);
	Info.ExpireDuration = 6.f;
	Info.Hyperlink = FSimpleDelegate::CreateLambda([WeakSelf, ChangelistName]()
	{
		if (TSharedPtr<FChangelistWatcher> This = WeakSelf.Pin())
		{
			This->OpenEditDescriptionWindow(ChangelistName);
		}
	});
	Info.HyperlinkText = LOCTEXT("EditDescriptionLink", "Edit Description...");
	if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Notification->SetCompletionState(SNotificationItem::CS_Success);
	}
}

void FChangelistWatcher::ShowToast(const FText& Text, bool bSuccess)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	FNotificationInfo Info(Text);
	Info.ExpireDuration = 4.f;
	if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Notification->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}
}

#undef LOCTEXT_NAMESPACE
