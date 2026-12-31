#include "AIActivity.h"

#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogChangeDescriptionGeneratorAI, Log, All);

namespace AIActivityPrivate
{
	/** Kept in memory at most. Older entries are dropped. */
	static constexpr int32 MaxEvents = 4000;
	/** One entry per package and transaction: moving a thousand World Partition actors adds a thousand. */
	static constexpr int32 MaxPackageEdits = 20000;
	/** Session logs bigger than this are skipped (a Claude Code session is usually well under 10 MB). */
	static constexpr int64 MaxLogFileSize = 64 * 1024 * 1024;
	/** Editor activity this long after a session's last message still counts as part of it (saves come last). */
	static const FTimespan SessionTail = FTimespan::FromMinutes(2.0);

	static FString GetHomeDirectory()
	{
#if PLATFORM_WINDOWS
		return FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
#else
		return FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
#endif
	}

	static FString NormalizeDirectory(FString Directory)
	{
		Directory = FPaths::ConvertRelativePathToFull(Directory);
		FPaths::NormalizeDirectoryName(Directory);
		return Directory + TEXT("/");
	}

	static FString NormalizePath(FString Path, const FString& BaseDirectory)
	{
		Path.TrimStartAndEndInline();
		FPaths::NormalizeFilename(Path);
		if (FPaths::IsRelative(Path) && !BaseDirectory.IsEmpty())
		{
			Path = BaseDirectory / Path;
		}
		Path = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Path);
		return Path;
	}

	static bool IsUnder(const FString& Path, const FString& DirectoryWithSlash)
	{
		return !DirectoryWithSlash.IsEmpty() && (Path + TEXT("/")).StartsWith(DirectoryWithSlash, ESearchCase::IgnoreCase);
	}

	static bool IsNoisyTransaction(const FString& Title)
	{
		return Title.IsEmpty()
			|| Title.StartsWith(TEXT("Select"), ESearchCase::IgnoreCase)
			|| Title.StartsWith(TEXT("Click"), ESearchCase::IgnoreCase)
			|| Title.StartsWith(TEXT("Deselect"), ESearchCase::IgnoreCase);
	}

	/** "/Game/Props/BP_Door.BP_Door" -> "/Game/Props/BP_Door"; anything else -> empty. */
	static FString ToPackageName(const FString& Text)
	{
		FString Candidate = Text.TrimStartAndEnd();
		if (!Candidate.StartsWith(TEXT("/Game/")) || Candidate.Contains(TEXT(" ")) || Candidate.Len() > 512)
		{
			return FString();
		}
		Candidate = FPackageName::ObjectPathToPackageName(Candidate);
		return FPackageName::IsValidLongPackageName(Candidate) ? Candidate : FString();
	}

	static void VisitStrings(const TSharedPtr<FJsonValue>& Value, TFunctionRef<void(const FString&)> Visitor, int32 Depth = 0)
	{
		if (!Value.IsValid() || Depth > 16)
		{
			return;
		}
		switch (Value->Type)
		{
		case EJson::String:
			Visitor(Value->AsString());
			break;
		case EJson::Array:
			for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
			{
				VisitStrings(Item, Visitor, Depth + 1);
			}
			break;
		case EJson::Object:
			if (const TSharedPtr<FJsonObject> Object = Value->AsObject())
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Object->Values)
				{
					VisitStrings(Pair.Value, Visitor, Depth + 1);
				}
			}
			break;
		default:
			break;
		}
	}

	static void VisitStrings(const TSharedPtr<FJsonObject>& Object, TFunctionRef<void(const FString&)> Visitor)
	{
		if (Object.IsValid())
		{
			VisitStrings(MakeShared<FJsonValueObject>(Object), Visitor);
		}
	}

	static TSharedPtr<FJsonObject> ParseLine(const FString& Line)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
		if (!FJsonSerializer::Deserialize(Reader, Object))
		{
			return nullptr;
		}
		return Object;
	}

	static void ExtendWindow(FAISession& Session, const TSharedPtr<FJsonObject>& Object)
	{
		FString Timestamp;
		FDateTime Time;
		if (Object.IsValid() && Object->TryGetStringField(TEXT("timestamp"), Timestamp) && FDateTime::ParseIso8601(*Timestamp, Time))
		{
			if (Session.StartUtc == FDateTime::MinValue() || Time < Session.StartUtc)
			{
				Session.StartUtc = Time;
			}
			if (Time > Session.EndUtc)
			{
				Session.EndUtc = Time;
			}
		}
	}

	/** Prompts that are really wrappers (slash commands, command output, system reminders) don't describe the work. */
	static bool IsRealPrompt(const FString& Text)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		return !Trimmed.IsEmpty() && !Trimmed.StartsWith(TEXT("<")) && !Trimmed.StartsWith(TEXT("Caveat:"));
	}

	static TArray<FString> GetProjectSourceRoots(const FString& ProjectDirectory)
	{
		TArray<FString> Roots;
		for (const TCHAR* Folder : { TEXT("Source"), TEXT("Config"), TEXT("Plugins"), TEXT("Content/Python") })
		{
			Roots.Add(ProjectDirectory / Folder);
		}
		return Roots;
	}

	/** Code and config files under the roots modified since CutoffUtc, with their modification times. */
	static TArray<TPair<FString, FDateTime>> FindChangedProjectFiles(const TArray<FString>& Roots, const FDateTime& CutoffUtc, int32 MaxFiles = 2000)
	{
		static const TSet<FString> Extensions = { TEXT("h"), TEXT("hpp"), TEXT("cpp"), TEXT("inl"), TEXT("cs"), TEXT("ini"), TEXT("py"), TEXT("json"), TEXT("uplugin"), TEXT("uproject"), TEXT("usf"), TEXT("ush") };
		TArray<TPair<FString, FDateTime>> Changed;
		for (const FString& Root : Roots)
		{
			if (!IFileManager::Get().DirectoryExists(*Root))
			{
				continue;
			}
			IFileManager::Get().IterateDirectoryStatRecursively(*Root, [&](const TCHAR* Path, const FFileStatData& Stat)
			{
				if (!Stat.bIsDirectory && Stat.ModificationTime >= CutoffUtc)
				{
					FString File(Path);
					FPaths::NormalizeFilename(File);
					if (Extensions.Contains(FPaths::GetExtension(File).ToLower()) && !File.Contains(TEXT("/Intermediate/")) && !File.Contains(TEXT("/Binaries/")))
					{
						Changed.Emplace(File, Stat.ModificationTime);
					}
				}
				return Changed.Num() < MaxFiles;
			});
		}
		return Changed;
	}

	struct FScanConfig
	{
		FString ProjectDirectory;
		FString ClaudeDirectory;
		FString CodexDirectory;
		bool bClaude = true;
		bool bCodex = true;
		int32 Days = 3;
	};

	static TArray<FString> FindRecentLogs(const FString& Root, const FDateTime& CutoffUtc)
	{
		TArray<FString> Logs;
		if (Root.IsEmpty() || !IFileManager::Get().DirectoryExists(*Root))
		{
			return Logs;
		}
		IFileManager::Get().IterateDirectoryStatRecursively(*Root, [&Logs, &CutoffUtc](const TCHAR* Path, const FFileStatData& Stat)
		{
			if (!Stat.bIsDirectory && Stat.ModificationTime >= CutoffUtc && Stat.FileSize <= MaxLogFileSize
				&& FCString::Stricmp(*FPaths::GetExtension(Path), TEXT("jsonl")) == 0)
			{
				Logs.Add(Path);
			}
			return true;
		});
		return Logs;
	}

	/** Keeps a session when it is about this project, or used Unreal MCP tools. */
	static bool IsRelevant(const FAISession& Session, const FString& Cwd, const FScanConfig& Config)
	{
		const FString CwdDirectory = Cwd.IsEmpty() ? FString() : NormalizeDirectory(Cwd);
		if (!CwdDirectory.IsEmpty() && CwdDirectory.StartsWith(Config.ProjectDirectory, ESearchCase::IgnoreCase))
		{
			return true;
		}
		for (const FString& File : Session.Files)
		{
			if (IsUnder(File, Config.ProjectDirectory))
			{
				return true;
			}
		}
		if (Session.Assets.Num() > 0)
		{
			return true;
		}
		for (const TPair<FString, int32>& Tool : Session.ToolCalls)
		{
			if (Tool.Key.Contains(TEXT("unreal"), ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	static void AddToolCall(FAISession& Session, const FString& Name, const TSharedPtr<FJsonObject>& Input)
	{
		if (Name.IsEmpty())
		{
			return;
		}
		++Session.ToolCalls.FindOrAdd(Name);
		VisitStrings(Input, [&Session](const FString& Text)
		{
			const FString PackageName = ToPackageName(Text);
			if (!PackageName.IsEmpty())
			{
				Session.Assets.AddUnique(PackageName);
			}
		});
	}

	static bool ReadClaudeSession(const FString& LogFile, const FScanConfig& Config, FAISession& OutSession)
	{
		FString Content;
		if (!FFileHelper::LoadFileToString(Content, *LogFile, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
		{
			return false;
		}
		TArray<FString> Lines;
		Content.ParseIntoArrayLines(Lines);
		Content.Empty();

		OutSession = FAISession();
		OutSession.Agent = TEXT("Claude Code");
		OutSession.Source = LogFile;
		FString Cwd, Summary, FirstPrompt;

		for (const FString& Line : Lines)
		{
			const TSharedPtr<FJsonObject> Object = ParseLine(Line);
			if (!Object.IsValid())
			{
				continue;
			}
			ExtendWindow(OutSession, Object);
			if (Cwd.IsEmpty())
			{
				Object->TryGetStringField(TEXT("cwd"), Cwd);
			}

			FString Type;
			Object->TryGetStringField(TEXT("type"), Type);
			if (Type == TEXT("summary"))
			{
				Object->TryGetStringField(TEXT("summary"), Summary);
				continue;
			}

			const TSharedPtr<FJsonObject>* Message = nullptr;
			if (!Object->TryGetObjectField(TEXT("message"), Message) || !Message || !Message->IsValid())
			{
				continue;
			}

			if (Type == TEXT("user") && FirstPrompt.IsEmpty())
			{
				bool bMeta = false;
				Object->TryGetBoolField(TEXT("isMeta"), bMeta);
				if (bMeta)
				{
					continue;
				}
				FString Text;
				const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
				if ((*Message)->TryGetStringField(TEXT("content"), Text))
				{
					// Plain text prompt.
				}
				else if ((*Message)->TryGetArrayField(TEXT("content"), Parts))
				{
					for (const TSharedPtr<FJsonValue>& Part : *Parts)
					{
						const TSharedPtr<FJsonObject> PartObject = Part.IsValid() ? Part->AsObject() : nullptr;
						FString PartType;
						if (PartObject.IsValid() && PartObject->TryGetStringField(TEXT("type"), PartType) && PartType == TEXT("text"))
						{
							PartObject->TryGetStringField(TEXT("text"), Text);
							break;
						}
					}
				}
				if (IsRealPrompt(Text))
				{
					FirstPrompt = Text.TrimStartAndEnd();
				}
			}
			else if (Type == TEXT("assistant"))
			{
				const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
				if (!(*Message)->TryGetArrayField(TEXT("content"), Parts))
				{
					continue;
				}
				for (const TSharedPtr<FJsonValue>& Part : *Parts)
				{
					const TSharedPtr<FJsonObject> PartObject = Part.IsValid() ? Part->AsObject() : nullptr;
					FString PartType, Name;
					if (!PartObject.IsValid() || !PartObject->TryGetStringField(TEXT("type"), PartType) || PartType != TEXT("tool_use"))
					{
						continue;
					}
					PartObject->TryGetStringField(TEXT("name"), Name);
					const TSharedPtr<FJsonObject>* Input = nullptr;
					PartObject->TryGetObjectField(TEXT("input"), Input);
					const TSharedPtr<FJsonObject> InputObject = Input ? *Input : nullptr;

					if (Name == TEXT("Edit") || Name == TEXT("Write") || Name == TEXT("MultiEdit") || Name == TEXT("NotebookEdit"))
					{
						FString Path;
						if (InputObject.IsValid() && (InputObject->TryGetStringField(TEXT("file_path"), Path) || InputObject->TryGetStringField(TEXT("notebook_path"), Path)))
						{
							OutSession.Files.AddUnique(NormalizePath(Path, Cwd));
						}
					}
					else if (Name.StartsWith(TEXT("mcp__")))
					{
						AddToolCall(OutSession, Name, InputObject);
					}
				}
			}
		}

		OutSession.Title = !Summary.IsEmpty() ? Summary : FirstPrompt;
		return OutSession.EndUtc > FDateTime::MinValue() && IsRelevant(OutSession, Cwd, Config);
	}

	/** File names in apply_patch text: "*** Update File: Source/Foo.cpp". */
	static void AddPatchFiles(FAISession& Session, FString Text, const FString& Cwd)
	{
		if (!Text.Contains(TEXT("*** ")))
		{
			return;
		}
		// Patches inside function-call arguments are JSON-escaped once more.
		Text.ReplaceInline(TEXT("\\n"), TEXT("\n"));
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			for (const TCHAR* Marker : { TEXT("*** Add File: "), TEXT("*** Update File: "), TEXT("*** Delete File: "), TEXT("*** Move to: ") })
			{
				if (Line.StartsWith(Marker))
				{
					Session.Files.AddUnique(NormalizePath(Line.RightChop(FCString::Strlen(Marker)), Cwd));
				}
			}
		}
	}

	static bool ReadCodexSession(const FString& LogFile, const FScanConfig& Config, FAISession& OutSession)
	{
		FString Content;
		if (!FFileHelper::LoadFileToString(Content, *LogFile, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
		{
			return false;
		}
		TArray<FString> Lines;
		Content.ParseIntoArrayLines(Lines);
		Content.Empty();

		OutSession = FAISession();
		OutSession.Agent = TEXT("Codex");
		OutSession.Source = LogFile;
		FString Cwd, FirstPrompt;

		for (const FString& Line : Lines)
		{
			const TSharedPtr<FJsonObject> Object = ParseLine(Line);
			if (!Object.IsValid())
			{
				continue;
			}
			ExtendWindow(OutSession, Object);

			// Newer logs wrap each item in {"type", "payload"}; older ones don't.
			const TSharedPtr<FJsonObject>* PayloadField = nullptr;
			const TSharedPtr<FJsonObject> Payload = Object->TryGetObjectField(TEXT("payload"), PayloadField) && PayloadField ? *PayloadField : Object;
			if (!Payload.IsValid())
			{
				continue;
			}
			if (Cwd.IsEmpty())
			{
				Payload->TryGetStringField(TEXT("cwd"), Cwd);
			}

			FString PayloadType;
			Payload->TryGetStringField(TEXT("type"), PayloadType);

			if (FirstPrompt.IsEmpty())
			{
				FString Text;
				if (PayloadType == TEXT("user_message"))
				{
					Payload->TryGetStringField(TEXT("message"), Text);
				}
				else if (PayloadType == TEXT("message"))
				{
					FString Role;
					const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
					if (Payload->TryGetStringField(TEXT("role"), Role) && Role == TEXT("user") && Payload->TryGetArrayField(TEXT("content"), Parts))
					{
						for (const TSharedPtr<FJsonValue>& Part : *Parts)
						{
							const TSharedPtr<FJsonObject> PartObject = Part.IsValid() ? Part->AsObject() : nullptr;
							FString PartText;
							if (PartObject.IsValid() && PartObject->TryGetStringField(TEXT("text"), PartText) && IsRealPrompt(PartText))
							{
								Text = PartText;
								break;
							}
						}
					}
				}
				if (IsRealPrompt(Text))
				{
					FirstPrompt = Text.TrimStartAndEnd();
				}
			}

			if (PayloadType == TEXT("function_call") || PayloadType == TEXT("custom_tool_call") || PayloadType == TEXT("local_shell_call"))
			{
				VisitStrings(Payload, [&OutSession, &Cwd](const FString& Text) { AddPatchFiles(OutSession, Text, Cwd); });

				FString Name;
				Payload->TryGetStringField(TEXT("name"), Name);
				if (!Name.IsEmpty() && Name != TEXT("shell") && Name != TEXT("apply_patch") && Name != TEXT("update_plan"))
				{
					// Arguments are a JSON string; parse it to find asset paths.
					TSharedPtr<FJsonObject> Arguments;
					FString ArgumentsText;
					if (Payload->TryGetStringField(TEXT("arguments"), ArgumentsText))
					{
						Arguments = ParseLine(ArgumentsText);
					}
					AddToolCall(OutSession, Name, Arguments);
				}
			}
		}

		OutSession.Title = FirstPrompt;
		return OutSession.EndUtc > FDateTime::MinValue() && IsRelevant(OutSession, Cwd, Config);
	}

	static TArray<FAISession> Scan(const FScanConfig& Config, FString& OutStatus)
	{
		const FDateTime Cutoff = FDateTime::UtcNow() - FTimespan::FromDays(Config.Days);
		TArray<FAISession> Result;
		int32 Read = 0;

		if (Config.bClaude)
		{
			for (const FString& LogFile : FindRecentLogs(Config.ClaudeDirectory / TEXT("projects"), Cutoff))
			{
				FAISession Session;
				++Read;
				if (ReadClaudeSession(LogFile, Config, Session) && Session.EndUtc >= Cutoff)
				{
					Result.Add(MoveTemp(Session));
				}
			}
		}
		if (Config.bCodex)
		{
			for (const FString& LogFile : FindRecentLogs(Config.CodexDirectory / TEXT("sessions"), Cutoff))
			{
				FAISession Session;
				++Read;
				if (ReadCodexSession(LogFile, Config, Session) && Session.EndUtc >= Cutoff)
				{
					Result.Add(MoveTemp(Session));
				}
			}
		}

		// Edits made without the tool's own edit tools (shell commands, scripts) only show up on disk.
		const TArray<TPair<FString, FDateTime>> ChangedFiles = FindChangedProjectFiles(GetProjectSourceRoots(Config.ProjectDirectory), Cutoff);
		for (FAISession& Session : Result)
		{
			const FDateTime WindowEnd = Session.EndUtc + SessionTail;
			for (const TPair<FString, FDateTime>& Changed : ChangedFiles)
			{
				if (Changed.Value >= Session.StartUtc && Changed.Value <= WindowEnd
					&& !Session.Files.ContainsByPredicate([&Changed](const FString& File) { return File.Equals(Changed.Key, ESearchCase::IgnoreCase); }))
				{
					Session.FilesChangedDuring.AddUnique(Changed.Key);
				}
			}
		}

		Result.Sort([](const FAISession& A, const FAISession& B) { return A.EndUtc > B.EndUtc; });
		OutStatus = Read == 0
			? FString::Printf(TEXT("No Claude Code or Codex session in the last %d day(s)."), Config.Days)
			: FString::Printf(TEXT("%d session(s) about this project, out of %d in the last %d day(s)."), Result.Num(), Read, Config.Days);
		return Result;
	}

	static FString JoinShort(const TArray<FString>& Names, int32 MaxNames = 4)
	{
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
	}

	static FString JoinCounts(const TMap<FString, int32>& Counts, int32 MaxEntries = 5)
	{
		TArray<TPair<FString, int32>> Sorted;
		for (const TPair<FString, int32>& Pair : Counts)
		{
			Sorted.Add(Pair);
		}
		Sorted.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B) { return A.Value > B.Value; });
		TArray<FString> Parts;
		for (int32 Index = 0; Index < Sorted.Num() && Index < MaxEntries; ++Index)
		{
			Parts.Add(Sorted[Index].Value > 1 ? FString::Printf(TEXT("%s x%d"), *Sorted[Index].Key, Sorted[Index].Value) : Sorted[Index].Key);
		}
		if (Sorted.Num() > MaxEntries)
		{
			Parts.Add(FString::Printf(TEXT("%d more"), Sorted.Num() - MaxEntries));
		}
		return FString::Join(Parts, TEXT(", "));
	}

	/** "mcp__unreal__spawn_actor" -> "spawn_actor". */
	static FString ShortToolName(const FString& Name)
	{
		const int32 Separator = Name.Find(TEXT("__"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		return Name.StartsWith(TEXT("mcp__")) && Separator > 3 ? Name.RightChop(Separator + 2) : Name;
	}

	/** World Partition actor packages read as "Arena (actors)"; other packages as their short name. */
	static FString DescribePackage(const FString& PackageName)
	{
		FString Level;
		if (ChangeDescriptionGenerator::GetExternalPackageLevel(PackageName, Level))
		{
			return FPackageName::GetShortName(Level) + TEXT(" (actors)");
		}
		return FPackageName::GetShortName(PackageName);
	}

	/** Everything the session did, ready for the description. */
	struct FDescribedSession
	{
		const FAISession* Session = nullptr;
		TArray<FString> CodeFiles;
		TArray<FString> Assets;
		TArray<FString> ChangedDuring;
		FString Edits;
		int32 TouchedChangelistFiles = 0;
		/** Without the files that only changed on disk meanwhile. */
		int32 EditedChangelistFiles = 0;
	};

	static FDescribedSession DescribeSession(const FAISession& Session, const TArray<FChangelistFile>& ChangelistFiles, const FAIActivityLog& Log)
	{
		FDescribedSession Described;
		Described.Session = &Session;

		TArray<FString> AssetPackages = Session.Assets;
		for (const FString& File : Session.Files)
		{
			FString PackageName;
			if (FPackageName::IsPackageFilename(File) && FPackageName::TryConvertFilenameToLongPackageName(File, PackageName))
			{
				AssetPackages.AddUnique(PackageName);
			}
			else
			{
				Described.CodeFiles.AddUnique(FPaths::GetCleanFilename(File));
			}
		}

		for (const FString& File : Session.FilesChangedDuring)
		{
			Described.ChangedDuring.AddUnique(FPaths::GetCleanFilename(File));
		}

		TMap<FString, int32> Edits;
		TArray<FString> Saved;
		Log.Describe(Session.StartUtc, Session.bActive ? FDateTime::UtcNow() : Session.EndUtc + SessionTail, Edits, Saved);
		if (Session.bManual)
		{
			// Hand-marked sessions: what was saved meanwhile is the AI's work.
			for (const FString& Package : Saved)
			{
				AssetPackages.AddUnique(Package);
			}
		}

		for (const FString& Package : AssetPackages)
		{
			Described.Assets.AddUnique(DescribePackage(Package));
		}

		TArray<FString> EditParts;
		if (Session.ToolCalls.Num() > 0)
		{
			TMap<FString, int32> ShortTools;
			for (const TPair<FString, int32>& Tool : Session.ToolCalls)
			{
				ShortTools.FindOrAdd(ShortToolName(Tool.Key)) += Tool.Value;
			}
			EditParts.Add(TEXT("tools: ") + JoinCounts(ShortTools));
		}
		if (Edits.Num() > 0)
		{
			EditParts.Add(TEXT("editor: ") + JoinCounts(Edits));
		}
		if (!Session.bManual && Saved.Num() > 0)
		{
			TArray<FString> SavedNames;
			for (const FString& Package : Saved)
			{
				SavedNames.AddUnique(DescribePackage(Package));
			}
			EditParts.Add(TEXT("saved: ") + JoinShort(SavedNames));
		}
		Described.Edits = FString::Join(EditParts, TEXT("; "));

		for (const FChangelistFile& File : ChangelistFiles)
		{
			auto SamePath = [&File](const FString& Path) { return Path.Equals(File.Filename, ESearchCase::IgnoreCase); };
			const bool bEdited = Session.Files.ContainsByPredicate(SamePath)
				|| (Session.bManual && Session.FilesChangedDuring.ContainsByPredicate(SamePath))
				|| (!File.PackageName.IsEmpty() && AssetPackages.Contains(File.PackageName))
				|| (!File.LevelPackageName.IsEmpty() && AssetPackages.Contains(File.LevelPackageName))
				|| (Session.bManual && !File.PackageName.IsEmpty() && Saved.Contains(File.PackageName));
			Described.EditedChangelistFiles += bEdited ? 1 : 0;
			Described.TouchedChangelistFiles += bEdited || Session.FilesChangedDuring.ContainsByPredicate(SamePath) ? 1 : 0;
		}
		return Described;
	}

	static FString FormatTimeRange(const FAISession& Session)
	{
		const FDateTime Start = Session.StartUtc + (FDateTime::Now() - FDateTime::UtcNow());
		const FDateTime End = (Session.bActive ? FDateTime::UtcNow() : Session.EndUtc) + (FDateTime::Now() - FDateTime::UtcNow());
		return FString::Printf(TEXT("%s %02d:%02d-%02d:%02d"), *Start.ToString(TEXT("%b %d")), Start.GetHour(), Start.GetMinute(), End.GetHour(), End.GetMinute());
	}

	static FString FormatInsert(const FDescribedSession& Described)
	{
		const FAISession& Session = *Described.Session;
		FString Text = GetDefault<UChangeDescriptionGeneratorProjectSettings>()->AIInsertFormat;
		if (Text.IsEmpty())
		{
			Text = TEXT("AI-assisted ({agent}): {title} ");
		}
		Text.ReplaceInline(TEXT("\\n"), TEXT("\n"));
		Text.ReplaceInline(TEXT("{agent}"), *Session.Agent);
		Text.ReplaceInline(TEXT("{title}"), *ChangeDescriptionGenerator::FirstLine(Session.Title.IsEmpty() ? FString(TEXT("(no prompt)")) : Session.Title, 100));
		Text.ReplaceInline(TEXT("{files}"), *JoinShort(Described.CodeFiles));
		Text.ReplaceInline(TEXT("{assets}"), *JoinShort(Described.Assets));
		Text.ReplaceInline(TEXT("{edits}"), *Described.Edits);
		Text.ReplaceInline(TEXT("{time}"), *FormatTimeRange(Session));
		return Text;
	}

	static FString FormatDetails(const FDescribedSession& Described)
	{
		const FAISession& Session = *Described.Session;
		TArray<FString> Lines;
		Lines.Add(FString::Printf(TEXT("AI-assisted (%s, %s): %s"), *Session.Agent, *FormatTimeRange(Session),
			*ChangeDescriptionGenerator::FirstLine(Session.Title.IsEmpty() ? FString(TEXT("(no prompt)")) : Session.Title, 200)));
		if (Described.CodeFiles.Num() > 0)
		{
			Lines.Add(TEXT("- Code: ") + JoinShort(Described.CodeFiles, 12));
		}
		if (Described.Assets.Num() > 0)
		{
			Lines.Add(TEXT("- Assets: ") + JoinShort(Described.Assets, 12));
		}
		if (Described.ChangedDuring.Num() > 0)
		{
			Lines.Add(TEXT("- Also changed on disk during the session: ") + JoinShort(Described.ChangedDuring, 12));
		}
		if (!Described.Edits.IsEmpty())
		{
			Lines.Add(TEXT("- ") + Described.Edits);
		}
		return TEXT("\n") + FString::Join(Lines, TEXT("\n")) + TEXT("\n");
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// FAIActivityLog

void FAIActivityLog::Initialize()
{
	PackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddSP(this, &FAIActivityLog::HandlePackageSaved);
	ObjectTransactedHandle = FCoreUObjectDelegates::OnObjectTransacted.AddSP(this, &FAIActivityLog::HandleObjectTransacted);
	if (GEditor)
	{
		if (UTransBuffer* Buffer = Cast<UTransBuffer>(GEditor->Trans))
		{
			TransBuffer = Buffer;
			TransactionHandle = Buffer->OnTransactionStateChanged().AddSP(this, &FAIActivityLog::HandleTransactionStateChanged);
		}
	}
}

void FAIActivityLog::Shutdown()
{
	UPackage::PackageSavedWithContextEvent.Remove(PackageSavedHandle);
	FCoreUObjectDelegates::OnObjectTransacted.Remove(ObjectTransactedHandle);
	if (UTransBuffer* Buffer = TransBuffer.Get())
	{
		Buffer->OnTransactionStateChanged().Remove(TransactionHandle);
	}
}

void FAIActivityLog::HandleObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event)
{
	// Sent for each changed object while a transaction is being finalized, right before TransactionFinalized.
	if (!Object || Event.GetEventType() != ETransactionObjectEventType::Finalized)
	{
		return;
	}
	const UPackage* Package = Object->GetPackage();
	if (Package && Package != GetTransientPackage() && !Package->HasAnyPackageFlags(PKG_PlayInEditor))
	{
		TransactedPackages.Add(Package->GetFName());
	}
}

TMap<FString, int32> FAIActivityLog::GetPackageEdits(const FString& PackageName) const
{
	TMap<FString, int32> Result;
	const FName Name(*PackageName);
	for (const FPackageEdit& Edit : PackageEdits)
	{
		if (!Edit.bUndone && Edit.PackageName == Name)
		{
			++Result.FindOrAdd(Edit.Title);
		}
	}
	return Result;
}

void FAIActivityLog::ForgetPackageEdits(const FString& PackageName)
{
	const FName Name(*PackageName);
	PackageEdits.RemoveAll([Name](const FPackageEdit& Edit) { return Edit.PackageName == Name; });
}

void FAIActivityLog::HandleTransactionStateChanged(const FTransactionContext& Context, ETransactionStateEventType State)
{
	if (State == ETransactionStateEventType::TransactionStarted || State == ETransactionStateEventType::TransactionCanceled)
	{
		TransactedPackages.Reset();
		return;
	}
	if (State == ETransactionStateEventType::UndoRedoFinalized)
	{
		// The same event for both: an undone edit can only be redone, and the other way around.
		for (FPackageEdit& Edit : PackageEdits)
		{
			if (Edit.TransactionId == Context.TransactionId)
			{
				Edit.bUndone = !Edit.bUndone;
			}
		}
		return;
	}
	if (State != ETransactionStateEventType::TransactionFinalized)
	{
		return;
	}
	const TSet<FName> ChangedPackages = MoveTemp(TransactedPackages);
	TransactedPackages.Reset();
	const FString Title = Context.Title.ToString();
	if (AIActivityPrivate::IsNoisyTransaction(Title))
	{
		return;
	}
	for (const FName ChangedPackage : ChangedPackages)
	{
		PackageEdits.Add({ Context.TransactionId, ChangedPackage, Title, false });
	}
	if (PackageEdits.Num() > AIActivityPrivate::MaxPackageEdits)
	{
		PackageEdits.RemoveAt(0, PackageEdits.Num() - AIActivityPrivate::MaxPackageEdits);
	}
	Transactions.Add({ FDateTime::UtcNow(), Title });
	if (Transactions.Num() > AIActivityPrivate::MaxEvents)
	{
		Transactions.RemoveAt(0, Transactions.Num() - AIActivityPrivate::MaxEvents);
	}
}

void FAIActivityLog::HandlePackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext SaveContext)
{
	if (!Package || SaveContext.IsProceduralSave() || (SaveContext.GetSaveFlags() & SAVE_FromAutosave) != 0)
	{
		return;
	}
	const FString Name = Package->GetName();
	if (Name.StartsWith(TEXT("/Temp/")) || Name.StartsWith(TEXT("/Engine/Transient")))
	{
		return;
	}
	Saves.Add({ FDateTime::UtcNow(), Name });
	if (Saves.Num() > AIActivityPrivate::MaxEvents)
	{
		Saves.RemoveAt(0, Saves.Num() - AIActivityPrivate::MaxEvents);
	}
}

void FAIActivityLog::Describe(const FDateTime& StartUtc, const FDateTime& EndUtc, TMap<FString, int32>& OutEdits, TArray<FString>& OutSavedPackages) const
{
	for (const FEvent& Event : Transactions)
	{
		if (Event.TimeUtc >= StartUtc && Event.TimeUtc <= EndUtc)
		{
			++OutEdits.FindOrAdd(Event.Text);
		}
	}
	for (const FEvent& Event : Saves)
	{
		if (Event.TimeUtc >= StartUtc && Event.TimeUtc <= EndUtc)
		{
			OutSavedPackages.AddUnique(Event.Text);
		}
	}
}

void FAIActivityLog::StartManualSession(const FString& Agent)
{
	if (bManualSessionActive)
	{
		EndManualSession();
	}
	ActiveManualSession = FAISession();
	ActiveManualSession.Agent = Agent;
	ActiveManualSession.Title = FString::Printf(TEXT("work done with %s"), *Agent);
	ActiveManualSession.StartUtc = FDateTime::UtcNow();
	ActiveManualSession.EndUtc = ActiveManualSession.StartUtc;
	ActiveManualSession.Source = TEXT("Tools > Change Description Generator > Start AI Session");
	ActiveManualSession.bManual = true;
	ActiveManualSession.bActive = true;
	bManualSessionActive = true;
}

void FAIActivityLog::EndManualSession()
{
	if (!bManualSessionActive)
	{
		return;
	}
	bManualSessionActive = false;
	ActiveManualSession.bActive = false;
	ActiveManualSession.EndUtc = FDateTime::UtcNow();
	const int32 Index = ManualSessions.Add(ActiveManualSession);
	const FDateTime Start = ActiveManualSession.StartUtc;

	// Code and config changed on disk meanwhile (pasted from a chat, or written by an agent). Scanned off the game thread.
	const TArray<FString> Roots = AIActivityPrivate::GetProjectSourceRoots(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
	TWeakPtr<FAIActivityLog> WeakSelf = AsShared();
	Async(EAsyncExecution::ThreadPool, [WeakSelf, Roots, Start, Index]()
	{
		TArray<FString> Changed;
		for (const TPair<FString, FDateTime>& File : AIActivityPrivate::FindChangedProjectFiles(Roots, Start, 500))
		{
			Changed.Add(File.Key);
		}
		AsyncTask(ENamedThreads::GameThread, [WeakSelf, Changed = MoveTemp(Changed), Index]()
		{
			if (TSharedPtr<FAIActivityLog> This = WeakSelf.Pin())
			{
				if (This->ManualSessions.IsValidIndex(Index))
				{
					This->ManualSessions[Index].Files = Changed;
				}
			}
		});
	});
}

FString FAIActivityLog::GetManualSessionLabel() const
{
	if (!bManualSessionActive)
	{
		return FString();
	}
	const FDateTime Local = ActiveManualSession.StartUtc + (FDateTime::Now() - FDateTime::UtcNow());
	return FString::Printf(TEXT("%s, since %02d:%02d"), *ActiveManualSession.Agent, Local.GetHour(), Local.GetMinute());
}

TArray<FAISession> FAIActivityLog::GetManualSessions() const
{
	TArray<FAISession> Result = ManualSessions;
	if (bManualSessionActive)
	{
		Result.Add(ActiveManualSession);
	}
	return Result;
}

// ---------------------------------------------------------------------------------------------------------------------
// FAIActivityScanner

void FAIActivityScanner::RequestScan(double MinInterval)
{
	const UChangeDescriptionGeneratorSettings* Settings = GetDefault<UChangeDescriptionGeneratorSettings>();
	if (Settings->AIAccess != EChangeDescriptionGeneratorAIAccess::Allowed)
	{
		Sessions.Reset();
		Status = Settings->AIAccess == EChangeDescriptionGeneratorAIAccess::Off
			? TEXT("Reading AI session logs is off (Editor Preferences > Plugins > Change Description Generator > AI Access).")
			: TEXT("Reading AI session logs needs your permission.");
		return;
	}
	if (bScanning || (LastScanTime > 0.0 && FPlatformTime::Seconds() - LastScanTime < MinInterval))
	{
		return;
	}

	using namespace AIActivityPrivate;
	FScanConfig Config;
	Config.ProjectDirectory = NormalizeDirectory(FPaths::ProjectDir());
	Config.bClaude = Settings->bReadClaudeCode;
	Config.bCodex = Settings->bReadCodex;
	Config.Days = FMath::Max(1, Settings->AIHistoryDays);

	const FString Home = GetHomeDirectory();
	Config.ClaudeDirectory = Settings->ClaudeConfigDirectory;
	if (Config.ClaudeDirectory.IsEmpty())
	{
		Config.ClaudeDirectory = FPlatformMisc::GetEnvironmentVariable(TEXT("CLAUDE_CONFIG_DIR"));
	}
	if (Config.ClaudeDirectory.IsEmpty() && !Home.IsEmpty())
	{
		Config.ClaudeDirectory = Home / TEXT(".claude");
	}
	Config.CodexDirectory = Settings->CodexHomeDirectory;
	if (Config.CodexDirectory.IsEmpty())
	{
		Config.CodexDirectory = FPlatformMisc::GetEnvironmentVariable(TEXT("CODEX_HOME"));
	}
	if (Config.CodexDirectory.IsEmpty() && !Home.IsEmpty())
	{
		Config.CodexDirectory = Home / TEXT(".codex");
	}

	bScanning = true;
	TWeakPtr<FAIActivityScanner> WeakSelf = AsShared();
	Async(EAsyncExecution::ThreadPool, [WeakSelf, Config = MoveTemp(Config)]()
	{
		FString ScanStatus;
		TArray<FAISession> Found = Scan(Config, ScanStatus);
		AsyncTask(ENamedThreads::GameThread, [WeakSelf, Found = MoveTemp(Found), ScanStatus = MoveTemp(ScanStatus)]() mutable
		{
			if (TSharedPtr<FAIActivityScanner> This = WeakSelf.Pin())
			{
				This->Sessions = MoveTemp(Found);
				This->Status = MoveTemp(ScanStatus);
				This->bScanning = false;
				This->LastScanTime = FPlatformTime::Seconds();
			}
		});
	});
}

// ---------------------------------------------------------------------------------------------------------------------
// Notes and suggestions

namespace AIActivity
{
	TArray<FString> GetManualSessionAgents()
	{
		return { TEXT("ChatGPT"), TEXT("Claude"), TEXT("Copilot"), TEXT("Gemini"), TEXT("Cursor"), TEXT("Other AI") };
	}

	FString GetNotesFile()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ChangeDescriptionGenerator/AINotes.jsonl"));
	}

	void AddNote(const FString& Agent, const FString& Summary, const TArray<FString>& Files)
	{
		const TSharedRef<FJsonObject> Note = MakeShared<FJsonObject>();
		Note->SetStringField(TEXT("time"), FDateTime::UtcNow().ToIso8601());
		Note->SetStringField(TEXT("agent"), Agent.IsEmpty() ? FString(TEXT("AI")) : Agent);
		Note->SetStringField(TEXT("summary"), Summary);
		TArray<TSharedPtr<FJsonValue>> FileValues;
		for (const FString& File : Files)
		{
			FileValues.Add(MakeShared<FJsonValueString>(File));
		}
		Note->SetArrayField(TEXT("files"), FileValues);

		FString Line;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
		FJsonSerializer::Serialize(Note, Writer);
		Line += TEXT("\n");

		const FString Path = GetNotesFile();
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		if (!FFileHelper::SaveStringToFile(Line, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
		{
			UE_LOG(LogChangeDescriptionGeneratorAI, Warning, TEXT("Could not write the AI note to %s"), *Path);
		}
	}

	TArray<FAISession> ReadNotes(int32 Days)
	{
		using namespace AIActivityPrivate;
		TArray<FAISession> Notes;
		FString Content;
		if (!FFileHelper::LoadFileToString(Content, *GetNotesFile(), FFileHelper::EHashOptions::None, FILEREAD_AllowWrite | FILEREAD_Silent))
		{
			return Notes;
		}

		const FDateTime Cutoff = FDateTime::UtcNow() - FTimespan::FromDays(FMath::Max(1, Days));
		const FString ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		TArray<FString> Lines;
		Content.ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			const TSharedPtr<FJsonObject> Object = ParseLine(Line);
			FString Time;
			FDateTime TimeUtc;
			if (!Object.IsValid() || !Object->TryGetStringField(TEXT("time"), Time) || !FDateTime::ParseIso8601(*Time, TimeUtc) || TimeUtc < Cutoff)
			{
				continue;
			}

			FAISession& Note = Notes.AddDefaulted_GetRef();
			Object->TryGetStringField(TEXT("agent"), Note.Agent);
			Object->TryGetStringField(TEXT("summary"), Note.Title);
			Note.StartUtc = TimeUtc;
			Note.EndUtc = TimeUtc;
			Note.Source = GetNotesFile();
			const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
			if (Object->TryGetArrayField(TEXT("files"), Files))
			{
				for (const TSharedPtr<FJsonValue>& File : *Files)
				{
					const FString Text = File.IsValid() ? File->AsString().TrimStartAndEnd() : FString();
					if (Text.IsEmpty())
					{
						continue;
					}
					const bool bPackage = Text.StartsWith(TEXT("/")) && !Text.Contains(TEXT(".")) && FPackageName::IsValidLongPackageName(Text) && !FPaths::FileExists(Text);
					if (bPackage)
					{
						Note.Assets.AddUnique(Text);
					}
					else
					{
						Note.Files.AddUnique(NormalizePath(Text, ProjectDirectory));
					}
				}
			}
			if (Note.Agent.IsEmpty())
			{
				Note.Agent = TEXT("AI");
			}
		}
		Notes.Sort([](const FAISession& A, const FAISession& B) { return A.EndUtc > B.EndUtc; });
		return Notes;
	}

	TArray<FString> DescribeSessionsTouching(const TArray<FChangelistFile>& ChangelistFiles, const TArray<FAISession>& Sessions, const FAIActivityLog& Log)
	{
		using namespace AIActivityPrivate;
		TArray<FDescribedSession> Described;
		for (const FAISession& Session : Sessions)
		{
			FDescribedSession Item = DescribeSession(Session, ChangelistFiles, Log);
			if (Item.EditedChangelistFiles > 0)
			{
				Described.Add(MoveTemp(Item));
			}
		}
		Described.StableSort([](const FDescribedSession& A, const FDescribedSession& B)
		{
			return A.EditedChangelistFiles != B.EditedChangelistFiles
				? A.EditedChangelistFiles > B.EditedChangelistFiles
				: A.Session->EndUtc > B.Session->EndUtc;
		});
		TArray<FString> Result;
		for (const FDescribedSession& Item : Described)
		{
			Result.Add(FormatInsert(Item));
		}
		return Result;
	}

	TArray<FChangelistSuggestion> BuildSuggestions(const TArray<FChangelistFile>& ChangelistFiles, const TArray<FAISession>& Sessions, const FAIActivityLog& Log)
	{
		using namespace AIActivityPrivate;
		constexpr int32 MaxSessions = 15;

		TArray<FDescribedSession> Described;
		for (const FAISession& Session : Sessions)
		{
			Described.Add(DescribeSession(Session, ChangelistFiles, Log));
		}
		// Sessions that touched the files being described first, then the most recent.
		Described.StableSort([](const FDescribedSession& A, const FDescribedSession& B)
		{
			if ((A.TouchedChangelistFiles > 0) != (B.TouchedChangelistFiles > 0))
			{
				return A.TouchedChangelistFiles > 0;
			}
			return A.Session->EndUtc > B.Session->EndUtc;
		});
		if (Described.Num() > MaxSessions)
		{
			Described.SetNum(MaxSessions);
		}

		TArray<FChangelistSuggestion> Result;

		// One entry for everything that touched these files.
		TArray<const FDescribedSession*> Touching;
		for (const FDescribedSession& Item : Described)
		{
			if (Item.TouchedChangelistFiles > 0)
			{
				Touching.Add(&Item);
			}
		}
		if (Touching.Num() > 1)
		{
			FString Insert, Details;
			TArray<FString> Agents;
			for (const FDescribedSession* Item : Touching)
			{
				Insert += FormatInsert(*Item);
				Details += FormatDetails(*Item);
				Agents.AddUnique(Item->Session->Agent);
			}
			FChangelistSuggestion& All = Result.AddDefaulted_GetRef();
			All.Label = FString::Printf(TEXT("All %d AI sessions on these files (%s)"), Touching.Num(), *FString::Join(Agents, TEXT(", ")));
			All.Tooltip = Details.TrimStartAndEnd();
			All.InsertText = Insert;
			All.AltInsertText = Details;
			All.Section = TEXT("Touched these files");
		}

		for (const FDescribedSession& Item : Described)
		{
			const FAISession& Session = *Item.Session;
			TArray<FString> Counts;
			if (Item.CodeFiles.Num() > 0)
			{
				Counts.Add(FString::Printf(TEXT("%d file(s)"), Item.CodeFiles.Num()));
			}
			if (Item.Assets.Num() > 0)
			{
				Counts.Add(FString::Printf(TEXT("%d asset(s)"), Item.Assets.Num()));
			}
			Counts.Add(Session.bActive ? FString(TEXT("in progress")) : ChangeDescriptionGenerator::FormatTimeAgo(Session.EndUtc));

			FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
			Suggestion.Label = FString::Printf(TEXT("[%s]  %s  (%s)"), *Session.Agent,
				*ChangeDescriptionGenerator::FirstLine(Session.Title.IsEmpty() ? FString(TEXT("(no prompt)")) : Session.Title, 60),
				*FString::Join(Counts, TEXT(", ")));
			Suggestion.Tooltip = FormatDetails(Item).TrimStartAndEnd() + TEXT("\n\n") + Session.Source;
			Suggestion.InsertText = FormatInsert(Item);
			Suggestion.AltInsertText = FormatDetails(Item);
			Suggestion.Section = Item.TouchedChangelistFiles > 0
				? FString(TEXT("Touched these files"))
				: Session.bManual ? FString(TEXT("AI sessions marked in the editor"))
				: Session.ToolCalls.Num() == 0 && Session.Source == GetNotesFile() ? FString(TEXT("Notes left by agents"))
				: FString(TEXT("Recent AI sessions"));
		}

		// Keep each section together.
		Result.StableSort([](const FChangelistSuggestion& A, const FChangelistSuggestion& B)
		{
			auto Rank = [](const FString& Section)
			{
				return Section == TEXT("Touched these files") ? 0 : Section == TEXT("AI sessions marked in the editor") ? 1 : Section == TEXT("Notes left by agents") ? 2 : 3;
			};
			return Rank(A.Section) < Rank(B.Section);
		});
		return Result;
	}
}
