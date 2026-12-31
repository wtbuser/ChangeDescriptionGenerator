#include "BrowserTaskScanner.h"

#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Internationalization/Regex.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SQLiteDatabase.h"

DEFINE_LOG_CATEGORY_STATIC(LogChangeDescriptionGeneratorBrowser, Log, All);

FString FBrowserTask::FormatInsertText() const
{
	FString Text = InsertFormat.IsEmpty() ? FString(TEXT("{id} ")) : InsertFormat;
	Text.ReplaceInline(TEXT("\\n"), TEXT("\n"));
	Text.ReplaceInline(TEXT("{id}"), *Id);
	Text.ReplaceInline(TEXT("{title}"), *Title);
	Text.ReplaceInline(TEXT("{url}"), *Url);
	Text.ReplaceInline(TEXT("{tracker}"), *Tracker);
	return Text;
}

namespace BrowserTaskScannerPrivate
{
	struct FScanPattern
	{
		FString Tracker;
		FString UrlPattern;
		FString InsertFormat;
	};

	struct FScanConfig
	{
		TArray<FScanPattern> Patterns;
		int32 HistoryDays = 7;
		int32 MaxTasks = 40;
		TArray<FString> ExtraHistoryFiles;
		FString TempDir;
	};

	enum class EBrowserKind : uint8
	{
		Chromium,
		Firefox,
	};

	struct FBrowserProfile
	{
		FString Browser;
		EBrowserKind Kind = EBrowserKind::Chromium;
		FString ProfileDir;
		FString HistoryFile;
	};

	struct FVisit
	{
		FString Url;
		FString Title;
		FDateTime TimeUtc;
	};

	/** Microseconds between 1601-01-01 (Chromium's epoch) and 1970-01-01. */
	static constexpr int64 ChromiumEpochOffsetMicroseconds = 11644473600000000LL;

	static FString GetEnv(const TCHAR* Name)
	{
		return FPlatformMisc::GetEnvironmentVariable(Name);
	}

	static TArray<FString> FindSubdirectories(const FString& Root)
	{
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *(Root / TEXT("*")), false, true);
		return Names;
	}

	static void AddChromiumProfiles(const FString& Browser, const FString& Root, TArray<FBrowserProfile>& OutProfiles)
	{
		if (Root.IsEmpty() || !IFileManager::Get().DirectoryExists(*Root))
		{
			return;
		}

		auto AddProfile = [&](const FString& ProfileDir)
		{
			const FString History = ProfileDir / TEXT("History");
			if (IFileManager::Get().FileExists(*History))
			{
				OutProfiles.Add({ Browser, EBrowserKind::Chromium, ProfileDir, History });
			}
		};

		// Opera keeps its single profile in the root.
		AddProfile(Root);
		for (const FString& Name : FindSubdirectories(Root))
		{
			if (Name == TEXT("Default") || Name.StartsWith(TEXT("Profile ")))
			{
				AddProfile(Root / Name);
			}
		}
	}

	static void AddFirefoxProfiles(const FString& Root, TArray<FBrowserProfile>& OutProfiles)
	{
		if (Root.IsEmpty() || !IFileManager::Get().DirectoryExists(*Root))
		{
			return;
		}
		for (const FString& Name : FindSubdirectories(Root))
		{
			const FString ProfileDir = Root / Name;
			const FString Places = ProfileDir / TEXT("places.sqlite");
			if (IFileManager::Get().FileExists(*Places))
			{
				OutProfiles.Add({ TEXT("Firefox"), EBrowserKind::Firefox, ProfileDir, Places });
			}
		}
	}

	static TArray<FBrowserProfile> FindProfiles(const FScanConfig& Config)
	{
		TArray<FBrowserProfile> Profiles;

#if PLATFORM_WINDOWS
		const FString Local = GetEnv(TEXT("LOCALAPPDATA"));
		const FString Roaming = GetEnv(TEXT("APPDATA"));
		AddChromiumProfiles(TEXT("Chrome"), Local / TEXT("Google/Chrome/User Data"), Profiles);
		AddChromiumProfiles(TEXT("Edge"), Local / TEXT("Microsoft/Edge/User Data"), Profiles);
		AddChromiumProfiles(TEXT("Brave"), Local / TEXT("BraveSoftware/Brave-Browser/User Data"), Profiles);
		AddChromiumProfiles(TEXT("Vivaldi"), Local / TEXT("Vivaldi/User Data"), Profiles);
		AddChromiumProfiles(TEXT("Chromium"), Local / TEXT("Chromium/User Data"), Profiles);
		AddChromiumProfiles(TEXT("Opera"), Roaming / TEXT("Opera Software/Opera Stable"), Profiles);
		AddChromiumProfiles(TEXT("Opera GX"), Roaming / TEXT("Opera Software/Opera GX Stable"), Profiles);
		AddFirefoxProfiles(Roaming / TEXT("Mozilla/Firefox/Profiles"), Profiles);
#elif PLATFORM_MAC
		const FString Support = GetEnv(TEXT("HOME")) / TEXT("Library/Application Support");
		AddChromiumProfiles(TEXT("Chrome"), Support / TEXT("Google/Chrome"), Profiles);
		AddChromiumProfiles(TEXT("Edge"), Support / TEXT("Microsoft Edge"), Profiles);
		AddChromiumProfiles(TEXT("Brave"), Support / TEXT("BraveSoftware/Brave-Browser"), Profiles);
		AddChromiumProfiles(TEXT("Vivaldi"), Support / TEXT("Vivaldi"), Profiles);
		AddChromiumProfiles(TEXT("Chromium"), Support / TEXT("Chromium"), Profiles);
		AddChromiumProfiles(TEXT("Opera"), Support / TEXT("com.operasoftware.Opera"), Profiles);
		AddFirefoxProfiles(Support / TEXT("Firefox/Profiles"), Profiles);
#elif PLATFORM_LINUX
		const FString Home = GetEnv(TEXT("HOME"));
		AddChromiumProfiles(TEXT("Chrome"), Home / TEXT(".config/google-chrome"), Profiles);
		AddChromiumProfiles(TEXT("Edge"), Home / TEXT(".config/microsoft-edge"), Profiles);
		AddChromiumProfiles(TEXT("Brave"), Home / TEXT(".config/BraveSoftware/Brave-Browser"), Profiles);
		AddChromiumProfiles(TEXT("Vivaldi"), Home / TEXT(".config/vivaldi"), Profiles);
		AddChromiumProfiles(TEXT("Chromium"), Home / TEXT(".config/chromium"), Profiles);
		AddChromiumProfiles(TEXT("Opera"), Home / TEXT(".config/opera"), Profiles);
		AddFirefoxProfiles(Home / TEXT(".mozilla/firefox"), Profiles);
		AddFirefoxProfiles(Home / TEXT("snap/firefox/common/.mozilla/firefox"), Profiles);
#endif

		for (const FString& File : Config.ExtraHistoryFiles)
		{
			if (!IFileManager::Get().FileExists(*File))
			{
				continue;
			}
			const bool bFirefox = FPaths::GetCleanFilename(File).Equals(TEXT("places.sqlite"), ESearchCase::IgnoreCase);
			Profiles.Add({ bFirefox ? FString(TEXT("Firefox")) : FString(TEXT("Browser")),
				bFirefox ? EBrowserKind::Firefox : EBrowserKind::Chromium, FPaths::GetPath(File), File });
		}
		return Profiles;
	}

	/** Copies a file the browser may hold open. SQLite databases bring their -wal / -journal file along. */
	static bool CopyForReading(const FString& Source, const FString& Destination, bool bWithSidecars)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (FileManager.Copy(*Destination, *Source, true, true, false, nullptr, FILEREAD_AllowWrite) != COPY_OK)
		{
			return false;
		}
		if (bWithSidecars)
		{
			for (const TCHAR* Suffix : { TEXT("-wal"), TEXT("-journal") })
			{
				const FString SourceSidecar = Source + Suffix;
				const FString DestinationSidecar = Destination + Suffix;
				if (!FileManager.FileExists(*SourceSidecar)
					|| FileManager.Copy(*DestinationSidecar, *SourceSidecar, true, true, false, nullptr, FILEREAD_AllowWrite) != COPY_OK)
				{
					FileManager.Delete(*DestinationSidecar, false, true, true);
				}
			}
		}
		return true;
	}

	static void DeleteCopy(const FString& Copy)
	{
		IFileManager& FileManager = IFileManager::Get();
		for (const TCHAR* Suffix : { TEXT(""), TEXT("-wal"), TEXT("-journal"), TEXT("-shm") })
		{
			FileManager.Delete(*(Copy + Suffix), false, true, true);
		}
	}

	static bool ReadHistory(const FBrowserProfile& Profile, const FString& CopyPath, int32 HistoryDays, TArray<FVisit>& OutVisits, FString& OutError)
	{
		if (!CopyForReading(Profile.HistoryFile, CopyPath, true))
		{
			OutError = FString::Printf(TEXT("could not copy %s"), *Profile.HistoryFile);
			return false;
		}

		bool bSuccess = false;
		{
			FSQLiteDatabase Database;
			// Read-write on our own copy, so SQLite can apply the write-ahead log.
			if (Database.Open(*CopyPath, ESQLiteDatabaseOpenMode::ReadWrite))
			{
				const int64 CutoffUnixMicroseconds = (FDateTime::UtcNow() - FTimespan::FromDays(HistoryDays)).ToUnixTimestamp() * 1000000LL;
				const bool bChromium = Profile.Kind == EBrowserKind::Chromium;
				const FString Query = bChromium
					? FString::Printf(TEXT("SELECT url, title, last_visit_time FROM urls WHERE last_visit_time > %lld ORDER BY last_visit_time DESC LIMIT 20000"),
						CutoffUnixMicroseconds + ChromiumEpochOffsetMicroseconds)
					: FString::Printf(TEXT("SELECT url, title, last_visit_date FROM moz_places WHERE last_visit_date > %lld ORDER BY last_visit_date DESC LIMIT 20000"),
						CutoffUnixMicroseconds);

				const int64 Rows = Database.Execute(*Query, [&OutVisits, bChromium](const FSQLitePreparedStatement& Statement)
				{
					FVisit Visit;
					int64 Time = 0;
					Statement.GetColumnValueByIndex(0, Visit.Url);
					Statement.GetColumnValueByIndex(1, Visit.Title);
					Statement.GetColumnValueByIndex(2, Time);
					if (bChromium)
					{
						Time -= ChromiumEpochOffsetMicroseconds;
					}
					Visit.TimeUtc = FDateTime::FromUnixTimestamp(Time / 1000000LL);
					OutVisits.Add(MoveTemp(Visit));
					return ESQLitePreparedStatementExecuteRowResult::Continue;
				});

				bSuccess = Rows >= 0;
				if (!bSuccess)
				{
					OutError = Database.GetLastError();
				}
				Database.Close();
			}
			else
			{
				OutError = FString::Printf(TEXT("could not open %s"), *Profile.HistoryFile);
			}
		}

		DeleteCopy(CopyPath);
		return bSuccess;
	}

	/** URLs of the tabs in a Chromium session file, oldest first. The file is binary; URLs are stored as plain ASCII. */
	static TArray<FString> ReadChromiumSessionUrls(const FBrowserProfile& Profile, const FString& CopyPath)
	{
		TArray<FString> Urls;

		FString SessionFile;
		FDateTime Newest = FDateTime::MinValue();
		const FString SessionsDir = Profile.ProfileDir / TEXT("Sessions");
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *(SessionsDir / TEXT("Session_*")), true, false);
		for (const FString& Name : Names)
		{
			const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*(SessionsDir / Name));
			if (Stamp > Newest)
			{
				Newest = Stamp;
				SessionFile = SessionsDir / Name;
			}
		}
		if (SessionFile.IsEmpty())
		{
			SessionFile = Profile.ProfileDir / TEXT("Current Session");
		}
		if (!IFileManager::Get().FileExists(*SessionFile))
		{
			return Urls;
		}

		TArray<uint8> Bytes;
		if (CopyForReading(SessionFile, CopyPath, false))
		{
			FFileHelper::LoadFileToArray(Bytes, *CopyPath, FILEREAD_Silent);
			DeleteCopy(CopyPath);
		}
		if (Bytes.Num() == 0)
		{
			return Urls;
		}

		const int32 Num = Bytes.Num();
		for (int32 Index = 0; Index + 8 < Num; ++Index)
		{
			if (Bytes[Index] != 'h' || Bytes[Index + 1] != 't' || Bytes[Index + 2] != 't' || Bytes[Index + 3] != 'p')
			{
				continue;
			}
			const int32 SchemeEnd = Index + (Bytes[Index + 4] == 's' ? 5 : 4);
			if (SchemeEnd + 3 > Num || Bytes[SchemeEnd] != ':' || Bytes[SchemeEnd + 1] != '/' || Bytes[SchemeEnd + 2] != '/')
			{
				continue;
			}

			int32 End = SchemeEnd + 3;
			while (End < Num && End - Index < 4096 && Bytes[End] > 0x20 && Bytes[End] < 0x7F)
			{
				++End;
			}

			TArray<ANSICHAR> Chars;
			Chars.Append(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Index), End - Index);
			Chars.Add('\0');
			Urls.Add(ANSI_TO_TCHAR(Chars.GetData()));
			Index = End;
		}
		return Urls;
	}

	/** Open tabs of a Firefox profile, from its (LZ4 compressed) session store. */
	static TArray<FVisit> ReadFirefoxSessionTabs(const FBrowserProfile& Profile, const FString& CopyPath)
	{
		TArray<FVisit> Tabs;

		FString SessionFile = Profile.ProfileDir / TEXT("sessionstore-backups/recovery.jsonlz4");
		if (!IFileManager::Get().FileExists(*SessionFile))
		{
			// Written when Firefox closes.
			SessionFile = Profile.ProfileDir / TEXT("sessionstore.jsonlz4");
		}

		TArray<uint8> Bytes;
		if (IFileManager::Get().FileExists(*SessionFile) && CopyForReading(SessionFile, CopyPath, false))
		{
			FFileHelper::LoadFileToArray(Bytes, *CopyPath, FILEREAD_Silent);
			DeleteCopy(CopyPath);
		}

		// "mozLz40\0", then the uncompressed size (uint32, little endian), then one LZ4 block.
		static const uint8 Magic[8] = { 'm', 'o', 'z', 'L', 'z', '4', '0', 0 };
		if (Bytes.Num() < 12 || FMemory::Memcmp(Bytes.GetData(), Magic, 8) != 0)
		{
			return Tabs;
		}
		const uint32 UncompressedSize = uint32(Bytes[8]) | (uint32(Bytes[9]) << 8) | (uint32(Bytes[10]) << 16) | (uint32(Bytes[11]) << 24);
		if (UncompressedSize == 0 || UncompressedSize > 512u * 1024u * 1024u)
		{
			return Tabs;
		}

		TArray<uint8> Json;
		Json.SetNumUninitialized(int32(UncompressedSize));
		if (!FCompression::UncompressMemory(NAME_LZ4, Json.GetData(), int32(UncompressedSize), Bytes.GetData() + 12, Bytes.Num() - 12))
		{
			UE_LOG(LogChangeDescriptionGeneratorBrowser, Verbose, TEXT("Could not decompress %s"), *SessionFile);
			return Tabs;
		}

		const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Json.GetData()), Json.Num());
		const FString JsonText(Converted.Length(), Converted.Get());

		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			return Tabs;
		}

		const TArray<TSharedPtr<FJsonValue>>* Windows = nullptr;
		if (!Root->TryGetArrayField(TEXT("windows"), Windows))
		{
			return Tabs;
		}
		for (const TSharedPtr<FJsonValue>& WindowValue : *Windows)
		{
			const TSharedPtr<FJsonObject> Window = WindowValue.IsValid() ? WindowValue->AsObject() : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* WindowTabs = nullptr;
			if (!Window.IsValid() || !Window->TryGetArrayField(TEXT("tabs"), WindowTabs))
			{
				continue;
			}
			for (const TSharedPtr<FJsonValue>& TabValue : *WindowTabs)
			{
				const TSharedPtr<FJsonObject> Tab = TabValue.IsValid() ? TabValue->AsObject() : nullptr;
				const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
				if (!Tab.IsValid() || !Tab->TryGetArrayField(TEXT("entries"), Entries) || Entries->Num() == 0)
				{
					continue;
				}

				// "index" is 1-based and points at the page the tab shows now.
				int32 EntryIndex = Entries->Num();
				Tab->TryGetNumberField(TEXT("index"), EntryIndex);
				EntryIndex = FMath::Clamp(EntryIndex, 1, Entries->Num()) - 1;

				const TSharedPtr<FJsonObject> Entry = (*Entries)[EntryIndex].IsValid() ? (*Entries)[EntryIndex]->AsObject() : nullptr;
				if (!Entry.IsValid())
				{
					continue;
				}

				FVisit Visit;
				Entry->TryGetStringField(TEXT("url"), Visit.Url);
				Entry->TryGetStringField(TEXT("title"), Visit.Title);
				double LastAccessedMs = 0.0;
				Tab->TryGetNumberField(TEXT("lastAccessed"), LastAccessedMs);
				Visit.TimeUtc = LastAccessedMs > 0.0 ? FDateTime::FromUnixTimestamp(int64(LastAccessedMs / 1000.0)) : FDateTime::UtcNow();
				if (!Visit.Url.IsEmpty())
				{
					Tabs.Add(MoveTemp(Visit));
				}
			}
		}
		return Tabs;
	}

	/** "[PROJ-12] Fix the crash - Jira" -> "Fix the crash". "Fix the crash · Issue #12 · org/repo · GitHub" -> "Fix the crash". */
	static FString CleanTitle(FString Title, const FString& Id)
	{
		Title.TrimStartAndEndInline();

		int32 Dot = INDEX_NONE;
		if (Title.FindChar(TEXT('·'), Dot) && Dot > 0)
		{
			Title.LeftInline(Dot);
			Title.TrimEndInline();
		}

		// Drop a short trailing site name: " - Jira", " | Linear", " - Boards".
		for (const TCHAR* Separator : { TEXT(" - "), TEXT(" | "), TEXT(" — "), TEXT(" – ") })
		{
			const int32 Position = Title.Find(Separator, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			if (Position > 0 && Title.Len() - Position <= 32)
			{
				Title.LeftInline(Position);
				Title.TrimEndInline();
			}
		}

		// Drop the id when the title starts with it: "[PROJ-12] ", "PROJ-12: ", "Bug 1234: ".
		const int32 IdPosition = Id.IsEmpty() ? INDEX_NONE : Title.Find(Id, ESearchCase::IgnoreCase);
		if (IdPosition != INDEX_NONE && IdPosition <= 16)
		{
			Title.RightChopInline(IdPosition + Id.Len());
			int32 Skip = 0;
			while (Skip < Title.Len() && FCString::Strchr(TEXT(" ]):#-–—"), Title[Skip]))
			{
				++Skip;
			}
			Title.RightChopInline(Skip);
		}
		return Title.TrimStartAndEnd();
	}

	struct FCompiledPattern
	{
		FScanPattern Source;
		FRegexPattern Pattern;
	};

	static void MatchUrl(const TArray<FCompiledPattern>& Patterns, const FString& Url, const FString& Title, const FDateTime& TimeUtc,
		const FString& Browser, bool bOpenTab, TMap<FString, FBrowserTask>& InOutTasks)
	{
		for (const FCompiledPattern& Compiled : Patterns)
		{
			FRegexMatcher Matcher(Compiled.Pattern, Url);
			if (!Matcher.FindNext())
			{
				continue;
			}
			FString Id = Matcher.GetCaptureGroup(1);
			if (Id.IsEmpty())
			{
				Id = Matcher.GetCaptureGroup(0);
			}
			if (Id.IsEmpty())
			{
				continue;
			}

			const FString Key = Compiled.Source.Tracker + TEXT("|") + Id;
			const FString CleanedTitle = CleanTitle(Title, Id);
			if (FBrowserTask* Existing = InOutTasks.Find(Key))
			{
				Existing->bOpenTab |= bOpenTab;
				if (TimeUtc > Existing->LastVisitUtc)
				{
					Existing->LastVisitUtc = TimeUtc;
				}
				if (Existing->Title.IsEmpty() && !CleanedTitle.IsEmpty())
				{
					Existing->Title = CleanedTitle;
				}
			}
			else
			{
				FBrowserTask Task;
				Task.Tracker = Compiled.Source.Tracker;
				Task.Id = Id;
				Task.Title = CleanedTitle;
				Task.Url = Url;
				Task.Browser = Browser;
				Task.InsertFormat = Compiled.Source.InsertFormat;
				Task.LastVisitUtc = TimeUtc;
				Task.bOpenTab = bOpenTab;
				InOutTasks.Add(Key, MoveTemp(Task));
			}
			// One tracker per URL.
			return;
		}
	}

	static TArray<FBrowserTask> Scan(const FScanConfig& Config, FString& OutStatus)
	{
		TArray<FCompiledPattern> Patterns;
		for (const FScanPattern& Pattern : Config.Patterns)
		{
			Patterns.Add({ Pattern, FRegexPattern(Pattern.UrlPattern) });
		}

		const TArray<FBrowserProfile> Profiles = FindProfiles(Config);
		IFileManager::Get().MakeDirectory(*Config.TempDir, true);

		TMap<FString, FBrowserTask> Tasks;
		TSet<FString> BrowsersRead;
		TArray<FString> Errors;

		for (int32 ProfileIndex = 0; ProfileIndex < Profiles.Num(); ++ProfileIndex)
		{
			const FBrowserProfile& Profile = Profiles[ProfileIndex];
			const FString CopyPath = Config.TempDir / FString::Printf(TEXT("Browser%d.tmp"), ProfileIndex);

			TArray<FVisit> Visits;
			FString Error;
			if (ReadHistory(Profile, CopyPath, Config.HistoryDays, Visits, Error))
			{
				BrowsersRead.Add(Profile.Browser);
			}
			else
			{
				Errors.Add(FString::Printf(TEXT("%s: %s"), *Profile.Browser, *Error));
			}

			TMap<FString, const FVisit*> VisitsByUrl;
			for (const FVisit& Visit : Visits)
			{
				VisitsByUrl.FindOrAdd(Visit.Url, &Visit);
			}

			// Open tabs.
			if (Profile.Kind == EBrowserKind::Chromium)
			{
				const TArray<FString> Urls = ReadChromiumSessionUrls(Profile, CopyPath);
				const FDateTime Now = FDateTime::UtcNow();
				for (int32 Index = Urls.Num() - 1; Index >= 0; --Index)
				{
					const FVisit* const* Visit = VisitsByUrl.Find(Urls[Index]);
					MatchUrl(Patterns, Urls[Index], Visit ? (*Visit)->Title : FString(), Visit ? (*Visit)->TimeUtc : Now, Profile.Browser, true, Tasks);
				}
			}
			else
			{
				for (const FVisit& Tab : ReadFirefoxSessionTabs(Profile, CopyPath))
				{
					MatchUrl(Patterns, Tab.Url, Tab.Title, Tab.TimeUtc, Profile.Browser, true, Tasks);
				}
			}

			// History.
			for (const FVisit& Visit : Visits)
			{
				MatchUrl(Patterns, Visit.Url, Visit.Title, Visit.TimeUtc, Profile.Browser, false, Tasks);
			}
		}

		TArray<FBrowserTask> Result;
		Tasks.GenerateValueArray(Result);
		Result.Sort([](const FBrowserTask& A, const FBrowserTask& B)
		{
			if (A.bOpenTab != B.bOpenTab)
			{
				return A.bOpenTab;
			}
			return A.LastVisitUtc > B.LastVisitUtc;
		});
		if (Result.Num() > Config.MaxTasks)
		{
			Result.SetNum(Config.MaxTasks);
		}

		TArray<FString> BrowserNames = BrowsersRead.Array();
		BrowserNames.Sort();
		if (Profiles.Num() == 0)
		{
			OutStatus = TEXT("No browser profile found on this machine.");
		}
		else if (BrowserNames.Num() == 0)
		{
			OutStatus = TEXT("Could not read any browser history. ") + FString::Join(Errors, TEXT("; "));
		}
		else
		{
			OutStatus = FString::Printf(TEXT("%d task(s) from %s, last %d day(s)."), Result.Num(), *FString::Join(BrowserNames, TEXT(", ")), Config.HistoryDays);
		}
		for (const FString& Error : Errors)
		{
			UE_LOG(LogChangeDescriptionGeneratorBrowser, Log, TEXT("%s"), *Error);
		}
		return Result;
	}
}

void FBrowserTaskScanner::RequestScan(double MinInterval)
{
	if (!GetDefault<UChangeDescriptionGeneratorProjectSettings>()->bAllowReadingBrowsers)
	{
		Tasks.Reset();
		Status = TEXT("Reading browsers is turned off for this project (Project Settings > Plugins > Change Description Generator).");
		return;
	}

	const UChangeDescriptionGeneratorSettings* Settings = GetDefault<UChangeDescriptionGeneratorSettings>();
	if (Settings->BrowserAccess != EChangeDescriptionGeneratorBrowserAccess::Allowed)
	{
		Tasks.Reset();
		Status = Settings->BrowserAccess == EChangeDescriptionGeneratorBrowserAccess::Off
			? TEXT("Reading browsers is off (Editor Preferences > Plugins > Change Description Generator > Browser Access).")
			: TEXT("Reading browsers needs your permission.");
		return;
	}
	if (bScanning || (LastScanTime > 0.0 && FPlatformTime::Seconds() - LastScanTime < MinInterval))
	{
		return;
	}

	using namespace BrowserTaskScannerPrivate;
	FScanConfig Config;
	Config.HistoryDays = Settings->BrowserHistoryDays;
	Config.MaxTasks = Settings->MaxBrowserTasks;
	Config.ExtraHistoryFiles = Settings->AdditionalBrowserHistoryFiles;
	Config.TempDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ChangeDescriptionGenerator"));
	for (const FChangeDescriptionGeneratorTrackerPattern& Pattern : GetDefault<UChangeDescriptionGeneratorProjectSettings>()->TrackerPatterns)
	{
		if (Pattern.bEnabled && !Pattern.UrlPattern.IsEmpty())
		{
			Config.Patterns.Add({ Pattern.Name, Pattern.UrlPattern, Pattern.InsertFormat });
		}
	}
	if (Config.Patterns.Num() == 0)
	{
		Tasks.Reset();
		Status = TEXT("No tracker patterns (Project Settings > Plugins > Change Description Generator).");
		return;
	}

	bScanning = true;
	TWeakPtr<FBrowserTaskScanner> WeakSelf = AsShared();
	Async(EAsyncExecution::ThreadPool, [WeakSelf, Config = MoveTemp(Config)]()
	{
		FString ScanStatus;
		TArray<FBrowserTask> Found = Scan(Config, ScanStatus);
		AsyncTask(ENamedThreads::GameThread, [WeakSelf, Found = MoveTemp(Found), ScanStatus = MoveTemp(ScanStatus)]() mutable
		{
			if (TSharedPtr<FBrowserTaskScanner> This = WeakSelf.Pin())
			{
				This->Tasks = MoveTemp(Found);
				This->Status = MoveTemp(ScanStatus);
				This->bScanning = false;
				This->LastScanTime = FPlatformTime::Seconds();
			}
		});
	});
}

TArray<FChangelistSuggestion> FBrowserTaskScanner::GetSuggestions() const
{
	TArray<FChangelistSuggestion> Result;
	for (const FBrowserTask& Task : Tasks)
	{
		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		Suggestion.Label = Task.Title.IsEmpty()
			? Task.Id
			: FString::Printf(TEXT("%s  %s"), *Task.Id, *ChangeDescriptionGenerator::FirstLine(Task.Title, 70));
		Suggestion.Tooltip = FString::Printf(TEXT("%s\n%s\n%s, %s, %s%s"),
			Task.Title.IsEmpty() ? *Task.Id : *Task.Title,
			*Task.Url,
			*Task.Tracker,
			*Task.Browser,
			*ChangeDescriptionGenerator::FormatTimeAgo(Task.LastVisitUtc),
			Task.bOpenTab ? TEXT(", open tab") : TEXT(""));
		Suggestion.InsertText = Task.FormatInsertText();
		Suggestion.AltInsertText = Task.Url + TEXT(" ");
		Suggestion.Section = Task.bOpenTab ? TEXT("Open tabs") : TEXT("History");
	}
	return Result;
}
