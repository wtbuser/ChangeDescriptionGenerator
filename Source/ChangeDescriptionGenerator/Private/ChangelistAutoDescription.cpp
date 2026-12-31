#include "ChangelistAutoDescription.h"

#include "AIActivity.h"
#include "BrowserTaskScanner.h"
#include "ChangeDescriptionGeneratorModule.h"
#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "ChangelistRules.h"
#include "JiraTaskSource.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Internationalization/Regex.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

namespace ChangeDescriptionGenerator
{
	namespace AutoPrivate
	{
		static constexpr int32 MaxNames = 4;
		static constexpr int32 MaxLevels = 3;
		static constexpr int32 MaxAILines = 2;
		/** Types ranked below this are supporting content: a lot of them reads better as a count than as names. */
		static constexpr int32 NamedRank = 60;

		/** What a file is. A higher rank says more about the change; supporting files fold into higher ranked ones that use them. */
		struct FAutoType
		{
			const TCHAR* ClassName;
			const TCHAR* Prefix;
			const TCHAR* Singular;
			const TCHAR* Plural;
			/** Empty when the type alone doesn't tell (a Blueprint can be anyone's). */
			const TCHAR* Department;
			int32 Rank;
		};

		static const FAutoType AssetTypes[] =
		{
			{ TEXT("World"),                    TEXT(""),      TEXT("level"),             TEXT("levels"),              TEXT("Level Design"), 100 },
			{ TEXT("WidgetBlueprint"),          TEXT("WBP_"),  TEXT("widget"),            TEXT("widgets"),             TEXT("UI"),           90 },
			{ TEXT("Blueprint"),                TEXT("BP_"),   TEXT("Blueprint"),         TEXT("Blueprints"),          TEXT(""),             90 },
			{ TEXT("AnimBlueprint"),            TEXT("ABP_"),  TEXT("anim Blueprint"),    TEXT("anim Blueprints"),     TEXT("Animation"),    85 },
			{ TEXT("ControlRigBlueprint"),      TEXT("CR_"),   TEXT("control rig"),       TEXT("control rigs"),        TEXT("Animation"),    80 },
			{ TEXT("LevelSequence"),            TEXT("LS_"),   TEXT("sequence"),          TEXT("sequences"),           TEXT(""),             75 },
			{ TEXT("NiagaraSystem"),            TEXT("NS_"),   TEXT("Niagara system"),    TEXT("Niagara systems"),     TEXT("VFX"),          70 },
			{ TEXT("ParticleSystem"),           TEXT("PS_"),   TEXT("particle system"),   TEXT("particle systems"),    TEXT("VFX"),          70 },
			{ TEXT("BehaviorTree"),             TEXT("BT_"),   TEXT("behavior tree"),     TEXT("behavior trees"),      TEXT(""),             70 },
			{ TEXT("DataTable"),                TEXT("DT_"),   TEXT("data table"),        TEXT("data tables"),         TEXT(""),             65 },
			{ TEXT("SkeletalMesh"),             TEXT("SK_"),   TEXT("skeletal mesh"),     TEXT("skeletal meshes"),     TEXT("Art"),          55 },
			{ TEXT("MetaSoundSource"),          TEXT("MSS_"),  TEXT("MetaSound"),         TEXT("MetaSounds"),          TEXT("Audio"),        55 },
			{ TEXT("StaticMesh"),               TEXT("SM_"),   TEXT("mesh"),              TEXT("meshes"),              TEXT("Art"),          50 },
			{ TEXT("SoundCue"),                 TEXT("SC_"),   TEXT("sound cue"),         TEXT("sound cues"),          TEXT("Audio"),        50 },
			{ TEXT("AnimMontage"),              TEXT("AM_"),   TEXT("montage"),           TEXT("montages"),            TEXT("Animation"),    48 },
			{ TEXT("BlendSpace"),               TEXT("BS_"),   TEXT("blend space"),       TEXT("blend spaces"),        TEXT("Animation"),    48 },
			{ TEXT("NiagaraEmitter"),           TEXT("NE_"),   TEXT("Niagara emitter"),   TEXT("Niagara emitters"),    TEXT("VFX"),          45 },
			{ TEXT("AnimSequence"),             TEXT("A_"),    TEXT("animation"),         TEXT("animations"),          TEXT("Animation"),    40 },
			{ TEXT("MaterialInstanceConstant"), TEXT("MI_"),   TEXT("material instance"), TEXT("material instances"),  TEXT("Art"),          37 },
			{ TEXT("Material"),                 TEXT("M_"),    TEXT("material"),          TEXT("materials"),           TEXT("Art"),          35 },
			{ TEXT("MaterialFunction"),         TEXT("MF_"),   TEXT("material function"), TEXT("material functions"),  TEXT("Art"),          33 },
			{ TEXT("SoundWave"),                TEXT("S_"),    TEXT("sound"),             TEXT("sounds"),              TEXT("Audio"),        30 },
			{ TEXT("Skeleton"),                 TEXT("SKEL_"), TEXT("skeleton"),          TEXT("skeletons"),           TEXT("Animation"),    20 },
			{ TEXT("PhysicsAsset"),             TEXT("PHYS_"), TEXT("physics asset"),     TEXT("physics assets"),      TEXT("Animation"),    20 },
			{ TEXT("Texture2D"),                TEXT("T_"),    TEXT("texture"),           TEXT("textures"),            TEXT("Art"),          10 },
			{ TEXT("TextureCube"),              TEXT("TC_"),   TEXT("texture"),           TEXT("textures"),            TEXT("Art"),          10 },
		};
		static const FAutoType OtherAssetType = { TEXT(""), TEXT(""), TEXT("asset"),       TEXT("assets"),       TEXT(""),            45 };
		static const FAutoType CodeType =       { TEXT(""), TEXT(""), TEXT("code file"),   TEXT("code files"),   TEXT("Engineering"), 88 };
		static const FAutoType ConfigType =     { TEXT(""), TEXT(""), TEXT("config file"), TEXT("config files"), TEXT("Engineering"), 45 };
		static const FAutoType OtherFileType =  { TEXT(""), TEXT(""), TEXT("file"),        TEXT("files"),        TEXT(""),            30 };

		enum class EVerb : uint8 { Added, Moved, Deleted, Updated };

		struct FItem
		{
			FString Name;
			FString PackageName;
			const FAutoType* Type = nullptr;
			EVerb Verb = EVerb::Updated;
			/** Index of the item this one supports, else INDEX_NONE. */
			int32 Root = INDEX_NONE;
			int32 NumFiles = 1;
			TMap<const FAutoType*, int32> Supporting;
			int32 NumSupporting = 0;
		};

		struct FLevelChange
		{
			FString Name;
			TArray<const FChangelistFile*> Edited, Added, Deleted;
			const FChangelistFile* LevelFile = nullptr;
			int32 Num() const { return Edited.Num() + Added.Num() + Deleted.Num() + (LevelFile ? 1 : 0); }
		};

		struct FClause
		{
			FString Text;
			int32 Score = 0;
			/** The names it mentions, to match tasks. */
			TArray<FString> Names;
		};

		static FString Count(int32 Num, const FAutoType& Type)
		{
			return FString::Printf(TEXT("%d %s"), Num, Num == 1 ? Type.Singular : Type.Plural);
		}

		/** "3 textures, 1 mesh", most important type first. */
		static FString CountTypes(const TMap<const FAutoType*, int32>& Counts)
		{
			// Several classes can read the same ("texture").
			TArray<TPair<const FAutoType*, int32>> Merged;
			for (const TPair<const FAutoType*, int32>& Entry : Counts)
			{
				TPair<const FAutoType*, int32>* Same = Merged.FindByPredicate([&Entry](const TPair<const FAutoType*, int32>& Other)
				{
					return FCString::Strcmp(Other.Key->Plural, Entry.Key->Plural) == 0;
				});
				if (Same)
				{
					Same->Value += Entry.Value;
				}
				else
				{
					Merged.Add(Entry);
				}
			}
			Merged.StableSort([](const TPair<const FAutoType*, int32>& A, const TPair<const FAutoType*, int32>& B) { return A.Key->Rank > B.Key->Rank; });
			TArray<FString> Parts;
			for (const TPair<const FAutoType*, int32>& Entry : Merged)
			{
				Parts.Add(Count(Entry.Value, *Entry.Key));
			}
			return FString::Join(Parts, TEXT(", "));
		}

		static const FAutoType& FindType(const FChangelistFile& File, const FString* ClassName)
		{
			const FString Extension = FPaths::GetExtension(File.Filename).ToLower();
			if (Extension == TEXT("umap"))
			{
				return AssetTypes[0];
			}
			// An asset of another project in the same workspace has no package name here, but its name still tells.
			if (!File.IsAsset() && Extension != TEXT("uasset"))
			{
				for (const TCHAR* Code : { TEXT("h"), TEXT("hpp"), TEXT("inl"), TEXT("cpp"), TEXT("c"), TEXT("cs"), TEXT("py"), TEXT("usf"), TEXT("ush") })
				{
					if (Extension == Code)
					{
						return CodeType;
					}
				}
				return Extension == TEXT("ini") || Extension == TEXT("uproject") || Extension == TEXT("uplugin") ? ConfigType : OtherFileType;
			}
			if (ClassName && !ClassName->IsEmpty())
			{
				for (const FAutoType& Type : AssetTypes)
				{
					if (*ClassName == Type.ClassName)
					{
						return Type;
					}
				}
				return OtherAssetType;
			}
			for (const FAutoType& Type : AssetTypes)
			{
				if (Type.Prefix[0] != 0 && File.ShortName.StartsWith(Type.Prefix, ESearchCase::CaseSensitive))
				{
					return Type;
				}
			}
			return OtherAssetType;
		}

		/** Titles that say nothing about what changed. */
		static bool IsVagueEdit(const FString& Title)
		{
			for (const TCHAR* Vague : { TEXT("Compile"), TEXT("Save"), TEXT("Open"), TEXT("Focus"), TEXT("Paste"), TEXT("Drag") })
			{
				if (Title.StartsWith(Vague, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
			return Title.Len() > 40;
		}

		/** The two most frequent edits of an asset: "add variable, set material". */
		static FString DescribeEdits(const TMap<FString, int32>* Edits)
		{
			TArray<TPair<FString, int32>> Sorted;
			if (Edits)
			{
				for (const TPair<FString, int32>& Edit : *Edits)
				{
					if (!IsVagueEdit(Edit.Key))
					{
						Sorted.Add(Edit);
					}
				}
			}
			Sorted.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B) { return A.Value != B.Value ? A.Value > B.Value : A.Key < B.Key; });
			TArray<FString> Parts;
			for (int32 Index = 0; Index < Sorted.Num() && Index < 2; ++Index)
			{
				FString Title = Sorted[Index].Key;
				Title[0] = FChar::ToLower(Title[0]);
				Parts.Add(Title);
			}
			return FString::Join(Parts, TEXT(", "));
		}

		/** "moved" when every one of these actors was only moved. "edited" as soon as one is unknown or different. */
		static FString GetActorVerb(const TArray<const FChangelistFile*>& Actors, const FAutoDescriptionInput& Input)
		{
			FString Common;
			for (const FChangelistFile* Actor : Actors)
			{
				const TMap<FString, int32>* Edits = Input.EditsByPackage.Find(Actor->PackageName);
				if (!Edits || Edits->Num() == 0)
				{
					return TEXT("edited");
				}
				for (const TPair<FString, int32>& Edit : *Edits)
				{
					const FString Verb = Edit.Key.StartsWith(TEXT("Move ")) ? TEXT("moved")
						: Edit.Key.StartsWith(TEXT("Rotate ")) ? TEXT("rotated")
						: Edit.Key.StartsWith(TEXT("Scale ")) ? TEXT("scaled")
						: TEXT("edited");
					if (!Common.IsEmpty() && Common != Verb)
					{
						return TEXT("edited");
					}
					Common = Verb;
				}
			}
			return Common.IsEmpty() ? FString(TEXT("edited")) : Common;
		}

		/** "added BP_Door_12", or "moved 12 actors". */
		static void AddActors(const FString& Verb, const TArray<const FChangelistFile*>& Actors, TArray<FString>& OutParts, TArray<FString>& OutNames)
		{
			if (Actors.Num() == 0)
			{
				return;
			}
			TArray<FString> Labels;
			for (const FChangelistFile* Actor : Actors)
			{
				// MakeFile's stand-ins for a label it couldn't read.
				if (!Actor->ActorLabel.IsEmpty() && Actor->ActorLabel != TEXT("deleted actor") && Actor->ActorLabel != TEXT("actor not loaded"))
				{
					Labels.Add(Actor->ActorLabel);
				}
			}
			OutNames.Append(Labels);
			OutParts.Add(Actors.Num() <= 2 && Labels.Num() == Actors.Num()
				? FString::Printf(TEXT("%s %s"), *Verb, *FString::Join(Labels, TEXT(", ")))
				: FString::Printf(TEXT("%s %d %s"), *Verb, Actors.Num(), Actors.Num() == 1 ? TEXT("actor") : TEXT("actors")));
		}

		static FClause DescribeLevel(const FLevelChange& Level, const FAutoDescriptionInput& Input)
		{
			FClause Clause;
			Clause.Score = 100 + FMath::Min(Level.Num(), 20);
			Clause.Names.Add(Level.Name);
			const EChangelistFileKind LevelKind = Level.LevelFile ? Level.LevelFile->Kind : EChangelistFileKind::Other;
			if (LevelKind == EChangelistFileKind::Deleted)
			{
				Clause.Text = TEXT("Deleted level ") + Level.Name;
				return Clause;
			}

			const int32 NumActors = Level.Edited.Num() + Level.Added.Num() + Level.Deleted.Num();
			if (LevelKind == EChangelistFileKind::Added)
			{
				Clause.Text = TEXT("Added level ") + Level.Name;
				if (NumActors > 0)
				{
					Clause.Text += FString::Printf(TEXT(" (%d %s)"), NumActors, NumActors == 1 ? TEXT("actor") : TEXT("actors"));
				}
				return Clause;
			}

			TArray<FString> Parts;
			AddActors(GetActorVerb(Level.Edited, Input), Level.Edited, Parts, Clause.Names);
			AddActors(TEXT("added"), Level.Added, Parts, Clause.Names);
			AddActors(TEXT("deleted"), Level.Deleted, Parts, Clause.Names);
			if (Parts.Num() > 0)
			{
				Clause.Text = Level.Name + TEXT(": ") + FString::Join(Parts, TEXT(", "));
				return Clause;
			}
			// Actors saved in the level file: the undo history is all there is.
			Clause.Text = TEXT("Updated level ") + Level.Name;
			const FString Edits = Level.LevelFile ? DescribeEdits(Input.EditsByPackage.Find(Level.LevelFile->PackageName)) : FString();
			if (!Edits.IsEmpty())
			{
				Clause.Text += FString::Printf(TEXT(" (%s)"), *Edits);
			}
			return Clause;
		}

		/** The folder that holds all the items, without the mount point: "Props/Rocks". Empty when they share none. */
		static FString GetCommonFolder(const TArray<const FItem*>& Items)
		{
			TArray<FString> Common;
			bool bFirst = true;
			for (const FItem* Item : Items)
			{
				TArray<FString> Folders;
				FPaths::GetPath(Item->PackageName).ParseIntoArray(Folders, TEXT("/"));
				if (bFirst)
				{
					Common = MoveTemp(Folders);
					bFirst = false;
					continue;
				}
				int32 Same = 0;
				while (Same < Common.Num() && Same < Folders.Num() && Common[Same] == Folders[Same])
				{
					++Same;
				}
				Common.SetNum(Same);
			}
			if (Common.Num() <= 1)
			{
				return FString();
			}
			Common.RemoveAt(0);
			return FString::Join(Common, TEXT("/"));
		}

		static FClause DescribeItems(EVerb Verb, TArray<const FItem*> Items, const FAutoDescriptionInput& Input)
		{
			Items.StableSort([](const FItem& A, const FItem& B)
			{
				return A.Type->Rank != B.Type->Rank ? A.Type->Rank > B.Type->Rank : A.NumSupporting > B.NumSupporting;
			});

			FClause Clause;
			const TCHAR* VerbText = TEXT("Updated");
			Clause.Score = Items[0]->Type->Rank;
			switch (Verb)
			{
			case EVerb::Added:   VerbText = TEXT("Added");   Clause.Score += 15; break;
			case EVerb::Moved:   VerbText = TEXT("Moved");   Clause.Score += 12; break;
			case EVerb::Deleted: VerbText = TEXT("Deleted"); Clause.Score += 10; break;
			default: break;
			}
			for (const FItem* Item : Items)
			{
				Clause.Names.Add(Item->Name);
			}

			const FString Folder = GetCommonFolder(Items);

			// A bulk change of supporting content: a count says it better than four names out of forty.
			if (Items.Num() > MaxNames && Items[0]->Type->Rank < NamedRank)
			{
				TMap<const FAutoType*, int32> Counts;
				for (const FItem* Item : Items)
				{
					++Counts.FindOrAdd(Item->Type);
				}
				Clause.Text = FString::Printf(TEXT("%s %s"), VerbText, *CountTypes(Counts));
				if (!Folder.IsEmpty())
				{
					Clause.Text += (Verb == EVerb::Moved ? TEXT(" to ") : TEXT(" in ")) + Folder;
				}
				return Clause;
			}

			TArray<FString> Names;
			TMap<const FAutoType*, int32> Rest;
			for (int32 Index = 0; Index < Items.Num(); ++Index)
			{
				const FItem& Item = *Items[Index];
				if (Index >= MaxNames)
				{
					++Rest.FindOrAdd(Item.Type);
					continue;
				}
				TArray<FString> Details;
				if (Verb == EVerb::Updated)
				{
					const FString Edits = DescribeEdits(Input.EditsByPackage.Find(Item.PackageName));
					if (!Edits.IsEmpty())
					{
						Details.Add(Edits);
					}
				}
				if (Item.NumSupporting > 0)
				{
					Details.Add(TEXT("+") + CountTypes(Item.Supporting));
				}
				Names.Add(Details.Num() > 0 ? FString::Printf(TEXT("%s (%s)"), *Item.Name, *FString::Join(Details, TEXT("; "))) : Item.Name);
			}
			Clause.Text = FString::Printf(TEXT("%s %s"), VerbText, *FString::Join(Names, TEXT(", ")));
			if (Rest.Num() > 0)
			{
				const int32 NumRest = Items.Num() - MaxNames;
				const FAutoType& RestType = *Rest.CreateConstIterator().Key();
				Clause.Text += Rest.Num() == 1
					? FString::Printf(TEXT(" and %d more %s"), NumRest, NumRest == 1 ? RestType.Singular : RestType.Plural)
					: FString::Printf(TEXT(" and %d more (%s)"), NumRest, *CountTypes(Rest));
			}
			if (Verb == EVerb::Moved && !Folder.IsEmpty())
			{
				Clause.Text += TEXT(" to ") + Folder;
			}
			return Clause;
		}

		/** Folds each supporting item (a texture) into the most important one that uses it (the Blueprint, through its mesh). */
		static void FoldSupporting(TArray<FItem>& Items, const FAutoDescriptionInput& Input)
		{
			TMap<FString, int32> ItemByPackage;
			for (int32 Index = 0; Index < Items.Num(); ++Index)
			{
				if (!Items[Index].PackageName.IsEmpty() && Items[Index].Verb != EVerb::Deleted)
				{
					ItemByPackage.Add(Items[Index].PackageName, Index);
				}
			}

			// Only follow references from a higher to a lower rank: there can't be a cycle, and a Blueprint never disappears
			// into another one.
			TArray<int32> Parents;
			Parents.Init(INDEX_NONE, Items.Num());
			for (const TPair<FString, int32>& User : ItemByPackage)
			{
				const TArray<FString>* References = Input.ReferencesByPackage.Find(User.Key);
				if (!References)
				{
					continue;
				}
				for (const FString& Reference : *References)
				{
					const int32* Used = ItemByPackage.Find(Reference);
					if (!Used || Items[*Used].Type->Rank >= FMath::Min(Items[User.Value].Type->Rank, NamedRank))
					{
						continue;
					}
					int32& Parent = Parents[*Used];
					if (Parent == INDEX_NONE || Items[User.Value].Type->Rank > Items[Parent].Type->Rank)
					{
						Parent = User.Value;
					}
				}
			}

			for (int32 Index = 0; Index < Items.Num(); ++Index)
			{
				int32 Root = Index;
				while (Parents[Root] != INDEX_NONE)
				{
					Root = Parents[Root];
				}
				if (Root != Index)
				{
					Items[Index].Root = Root;
					++Items[Root].Supporting.FindOrAdd(Items[Index].Type);
					++Items[Root].NumSupporting;
				}
			}
		}

		/** The department most of the files point to, or empty when they disagree or don't tell. */
		static FString GuessDepartment(const TArray<FItem>& Items, const TArray<FLevelChange>& Levels, const FAutoDescriptionInput& Input)
		{
			TMap<FString, int32> Votes;
			int32 Total = 0;
			auto Vote = [&Votes, &Total](const TCHAR* Department, int32 Num)
			{
				Total += Num;
				Votes.FindOrAdd(Department) += Num;
			};
			for (const FItem& Item : Items)
			{
				if (Item.Root == INDEX_NONE)
				{
					Vote(Item.Type->Department, Item.NumFiles + Item.NumSupporting);
				}
			}
			for (const FLevelChange& Level : Levels)
			{
				Vote(TEXT("Level Design"), Level.Num());
			}
			for (const TPair<FString, int32>& Entry : Votes)
			{
				if (!Entry.Key.IsEmpty() && Entry.Value * 3 >= Total * 2)
				{
					const FString* Known = Input.Departments.FindByPredicate([&Entry](const FString& Name) { return Name.Equals(Entry.Key, ESearchCase::IgnoreCase); });
					return Known ? *Known : FString();
				}
			}
			return FString();
		}

		/** "BP_FrontDoor_12" -> front, door. Without the words that would match any task. */
		static void AddWords(const FString& Text, TSet<FString>& OutWords)
		{
			static const TSet<FString> Ignored = {
				TEXT("the"), TEXT("and"), TEXT("for"), TEXT("with"), TEXT("when"), TEXT("from"), TEXT("into"), TEXT("not"), TEXT("are"), TEXT("can"),
				TEXT("fix"), TEXT("add"), TEXT("new"), TEXT("bug"), TEXT("task"), TEXT("update"), TEXT("remove"), TEXT("change"), TEXT("make"), TEXT("crash"),
				TEXT("level"), TEXT("map"), TEXT("actor"), TEXT("asset"), TEXT("mesh"), TEXT("material"), TEXT("texture"), TEXT("blueprint"), TEXT("static"),
				TEXT("game"), TEXT("test"), TEXT("base"), TEXT("default"), TEXT("main"), TEXT("wbp"), TEXT("abp"), TEXT("cpp"), TEXT("skel"), TEXT("phy"),
				TEXT("editor"), TEXT("unreal"), TEXT("component"), TEXT("file"),
			};
			FString Word;
			auto Flush = [&Word, &OutWords]()
			{
				Word.ToLowerInline();
				if (Word.Len() > 3 && Word.EndsWith(TEXT("s")) && !Word.EndsWith(TEXT("ss")))
				{
					Word.LeftChopInline(1);
				}
				if (Word.Len() >= 3 && !Ignored.Contains(Word))
				{
					OutWords.Add(Word);
				}
				Word.Reset();
			};
			for (int32 Index = 0; Index < Text.Len(); ++Index)
			{
				const TCHAR Character = Text[Index];
				if (!FChar::IsAlpha(Character))
				{
					Flush();
					continue;
				}
				if (FChar::IsUpper(Character) && Index > 0 && FChar::IsLower(Text[Index - 1]))
				{
					Flush();
				}
				Word.AppendChar(Character);
			}
			Flush();
		}

		/** The one task the change is clearly about, or null. A wrong task id is worse than none, so a tie counts as none. */
		static const FAutoTask* FindTask(const TArray<FClause>& Clauses, const FAutoDescriptionInput& Input)
		{
			if (Input.bHasTask)
			{
				return nullptr;
			}
			TSet<FString> AllWords, HeadlineWords;
			for (int32 Index = 0; Index < Clauses.Num(); ++Index)
			{
				for (const FString& Name : Clauses[Index].Names)
				{
					AddWords(Name, AllWords);
					if (Index == 0)
					{
						AddWords(Name, HeadlineWords);
					}
				}
			}

			const FAutoTask* Best = nullptr;
			int32 BestScore = 0;
			bool bTie = false;
			for (const FAutoTask& Task : Input.Tasks)
			{
				TSet<FString> TitleWords;
				AddWords(Task.Title, TitleWords);
				const int32 Shared = TitleWords.Intersect(AllWords).Num();
				if (Shared == 0 || (Shared == 1 && !(Task.bCurrent && TitleWords.Intersect(HeadlineWords).Num() == 1)))
				{
					continue;
				}
				if (Shared > BestScore)
				{
					Best = &Task;
					BestScore = Shared;
					bTie = false;
				}
				else if (Shared == BestScore)
				{
					bTie = true;
				}
			}
			return bTie ? nullptr : Best;
		}

		static FString FormatDepartment(const FString& Format, const FString& Department)
		{
			FString Result = Format.IsEmpty() ? FString(TEXT("{0} ")) : Format;
			Result.ReplaceInline(TEXT("\\n"), TEXT("\n"));
			Result.ReplaceInline(TEXT("{0}"), *Department);
			return Result;
		}

		static FString NormalizeLines(const FString& Text)
		{
			return Text.Replace(TEXT("\r\n"), TEXT("\n"));
		}
	}

	FString DraftDescription(const FAutoDescriptionInput& Input)
	{
		using namespace AutoPrivate;

		// Levels, and everything else.
		TArray<FLevelChange> Levels;
		TArray<const FChangelistFile*> Redirectors;
		TArray<const FChangelistFile*> Others;
		for (const FChangelistFile& File : Input.Files)
		{
			if (!File.bIsExternalActor && File.LevelPackageName.IsEmpty())
			{
				const FString* ClassName = Input.ClassByPackage.Find(File.PackageName);
				(ClassName && *ClassName == TEXT("ObjectRedirector") ? Redirectors : Others).Add(&File);
				continue;
			}
			const FString LevelName = File.GetLevelName().IsEmpty() ? FString(TEXT("World Partition")) : File.GetLevelName();
			FLevelChange* Level = Levels.FindByPredicate([&LevelName](const FLevelChange& Other) { return Other.Name == LevelName; });
			if (!Level)
			{
				Level = &Levels.AddDefaulted_GetRef();
				Level->Name = LevelName;
			}
			if (!File.bIsExternalActor)
			{
				Level->LevelFile = &File;
			}
			else
			{
				(File.Kind == EChangelistFileKind::Added ? Level->Added : File.Kind == EChangelistFileKind::Deleted ? Level->Deleted : Level->Edited).Add(&File);
			}
		}

		// A move or rename in the editor is an add plus a delete, or plus a redirector left at the old place.
		TSet<const FChangelistFile*> MovedFrom, MovedTo;
		TMultiMap<FString, const FChangelistFile*> OldPlaces;
		for (const FChangelistFile* File : Others)
		{
			if (File->IsAsset() && File->Kind == EChangelistFileKind::Deleted)
			{
				OldPlaces.Add(File->ShortName, File);
			}
		}
		for (const FChangelistFile* File : Redirectors)
		{
			OldPlaces.Add(File->ShortName, File);
		}
		for (const FChangelistFile* File : Others)
		{
			if (File->IsAsset() && File->Kind == EChangelistFileKind::Added)
			{
				if (const FChangelistFile* const* Old = OldPlaces.Find(File->ShortName))
				{
					MovedFrom.Add(*Old);
					MovedTo.Add(File);
					OldPlaces.Remove(File->ShortName, *Old);
				}
			}
		}

		TArray<FItem> Items;
		for (const FChangelistFile* File : Others)
		{
			if (MovedFrom.Contains(File))
			{
				continue;
			}
			FItem Item;
			Item.Name = File->ShortName;
			Item.Name.RemoveFromEnd(TEXT(".uasset"));
			Item.Name.RemoveFromEnd(TEXT(".umap"));
			Item.PackageName = File->PackageName;
			Item.Type = &FindType(*File, Input.ClassByPackage.Find(File->PackageName));
			Item.Verb = MovedTo.Contains(File) ? EVerb::Moved
				: File->Kind == EChangelistFileKind::Added ? EVerb::Added
				: File->Kind == EChangelistFileKind::Deleted ? EVerb::Deleted
				: EVerb::Updated;
			if (Item.Type == &CodeType)
			{
				// Door.h and Door.cpp are one thing.
				Item.Name = FPaths::GetBaseFilename(File->ShortName);
				FItem* Pair = Items.FindByPredicate([&Item](const FItem& Other) { return Other.Type == Item.Type && Other.Verb == Item.Verb && Other.Name == Item.Name; });
				if (Pair)
				{
					++Pair->NumFiles;
					continue;
				}
			}
			Items.Add(MoveTemp(Item));
		}
		FoldSupporting(Items, Input);

		TArray<FClause> Clauses;
		Levels.StableSort([](const FLevelChange& A, const FLevelChange& B) { return A.Num() > B.Num(); });
		for (int32 Index = 0; Index < Levels.Num() && Index < MaxLevels; ++Index)
		{
			Clauses.Add(DescribeLevel(Levels[Index], Input));
		}
		for (const EVerb Verb : { EVerb::Added, EVerb::Moved, EVerb::Deleted, EVerb::Updated })
		{
			TArray<const FItem*> WithVerb;
			for (const FItem& Item : Items)
			{
				if (Item.Verb == Verb && Item.Root == INDEX_NONE)
				{
					WithVerb.Add(&Item);
				}
			}
			if (WithVerb.Num() > 0)
			{
				Clauses.Add(DescribeItems(Verb, MoveTemp(WithVerb), Input));
			}
		}
		if (Levels.Num() > MaxLevels)
		{
			const int32 NumMore = Levels.Num() - MaxLevels;
			FClause& More = Clauses.AddDefaulted_GetRef();
			More.Text = FString::Printf(TEXT("Changed %d more %s"), NumMore, NumMore == 1 ? TEXT("level") : TEXT("levels"));
		}
		int32 NumRedirectors = 0;
		for (const FChangelistFile* File : Redirectors)
		{
			NumRedirectors += MovedFrom.Contains(File) ? 0 : 1;
		}
		if (NumRedirectors > 0)
		{
			FClause& Clause = Clauses.AddDefaulted_GetRef();
			Clause.Text = FString::Printf(TEXT("Changed %d %s"), NumRedirectors, NumRedirectors == 1 ? TEXT("redirector") : TEXT("redirectors"));
		}
		if (Clauses.Num() == 0)
		{
			return FString();
		}
		Clauses.StableSort([](const FClause& A, const FClause& B) { return A.Score > B.Score; });

		// First line: department, task, and the most important change.
		FString Prefix = Input.RulePrefix;
		if (Prefix.IsEmpty())
		{
			const FString Department = GuessDepartment(Items, Levels, Input);
			const bool bAlreadyTagged = Input.Departments.ContainsByPredicate([&Input](const FString& Name)
			{
				return Input.ExistingText.Contains(FormatDepartment(Input.DepartmentFormat, Name).TrimStartAndEnd());
			});
			if (!Department.IsEmpty() && !bAlreadyTagged)
			{
				Prefix = FormatDepartment(Input.DepartmentFormat, Department);
			}
		}
		else if (Input.ExistingText.Contains(Prefix.TrimStartAndEnd()))
		{
			Prefix.Reset();
		}

		FString Draft = Prefix;
		if (const FAutoTask* Task = FindTask(Clauses, Input))
		{
			Draft += Task->InsertText;
		}
		if (!Draft.IsEmpty() && !FChar::IsWhitespace(Draft[Draft.Len() - 1]))
		{
			Draft += TEXT(" ");
		}
		Draft += Clauses[0].Text + TEXT(".");

		if (Clauses.Num() > 1)
		{
			TArray<FString> Rest;
			for (int32 Index = 1; Index < Clauses.Num(); ++Index)
			{
				Rest.Add(Clauses[Index].Text + TEXT("."));
			}
			Draft += TEXT("\n") + FString::Join(Rest, TEXT(" "));
		}
		int32 NumAILines = 0;
		for (const FString& Line : Input.AILines)
		{
			const FString Trimmed = NormalizeLines(Line).TrimStartAndEnd();
			if (NumAILines < MaxAILines && !Trimmed.IsEmpty() && !NormalizeLines(Input.ExistingText).Contains(Trimmed))
			{
				Draft += TEXT("\n") + Trimmed;
				++NumAILines;
			}
		}
		return Draft;
	}

	FString RemoveDraft(const FString& Text, const FString& PreviousDraft)
	{
		const FString Existing = AutoPrivate::NormalizeLines(Text);
		const int32 Position = PreviousDraft.IsEmpty() ? INDEX_NONE : Existing.Find(PreviousDraft, ESearchCase::CaseSensitive);
		return Position == INDEX_NONE ? Existing : Existing.Left(Position) + Existing.Mid(Position + PreviousDraft.Len());
	}

	FString MergeDraft(const FString& ExistingText, const FString& PreviousDraft, const FString& Draft)
	{
		const FString Existing = AutoPrivate::NormalizeLines(ExistingText);
		const int32 Position = PreviousDraft.IsEmpty() ? INDEX_NONE : Existing.Find(PreviousDraft, ESearchCase::CaseSensitive);
		if (Position != INDEX_NONE)
		{
			return Existing.Left(Position) + Draft + Existing.Mid(Position + PreviousDraft.Len());
		}
		const FString Trimmed = Existing.TrimEnd();
		if (Trimmed.IsEmpty())
		{
			return Draft;
		}
		// After a tag or a label ("[Audio] ", "Summary:"), go on along the same line.
		if (Trimmed.EndsWith(TEXT("]")) || Trimmed.EndsWith(TEXT(":")))
		{
			return Trimmed + TEXT(" ") + Draft;
		}
		return Existing + (Existing.EndsWith(TEXT("\n")) ? TEXT("") : TEXT("\n")) + Draft;
	}

	FAutoDescriptionInput GatherAutoInput(const TArray<FChangelistFile>& Files, const FString& ExistingText)
	{
		FAutoDescriptionInput Input;
		Input.Files = Files;
		Input.ExistingText = ExistingText;
		Input.RulePrefix = GetDescriptionPrefix(Files);

		const UChangeDescriptionGeneratorProjectSettings* Settings = GetDefault<UChangeDescriptionGeneratorProjectSettings>();
		for (const FChangeDescriptionGeneratorCategory& Category : Settings->Categories)
		{
			if (Category.bEnabled && Category.Name == TEXT("Department"))
			{
				Input.Departments = Category.Entries;
				Input.DepartmentFormat = Category.InsertFormat;
			}
		}

		FChangeDescriptionGeneratorModule& Module = FChangeDescriptionGeneratorModule::Get();
		const TSharedRef<FAIActivityLog> Log = Module.GetAIActivityLog();

		TSet<FString> Packages;
		for (const FChangelistFile& File : Files)
		{
			if (File.IsAsset())
			{
				Packages.Add(File.PackageName);
			}
		}
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		for (const FChangelistFile& File : Files)
		{
			if (!File.IsAsset())
			{
				continue;
			}
			TMap<FString, int32> Edits = Log->GetPackageEdits(File.PackageName);
			if (Edits.Num() > 0)
			{
				Input.EditsByPackage.Add(File.PackageName, MoveTemp(Edits));
			}
			// Actors are counted by level, and a level uses everything: neither says what supports what.
			if (!AssetRegistry || File.bIsExternalActor || !File.LevelPackageName.IsEmpty())
			{
				continue;
			}
			TArray<FAssetData> Assets;
			AssetRegistry->GetAssetsByPackageName(FName(*File.PackageName), Assets);
			if (Assets.Num() > 0)
			{
				const FAssetData* Main = Assets.FindByPredicate([](const FAssetData& Asset) { return Asset.IsUAsset(); });
				Input.ClassByPackage.Add(File.PackageName, (Main ? *Main : Assets[0]).AssetClassPath.GetAssetName().ToString());
			}
			TArray<FName> Dependencies;
			AssetRegistry->GetDependencies(FName(*File.PackageName), Dependencies);
			TArray<FString> References;
			for (const FName Dependency : Dependencies)
			{
				const FString Name = Dependency.ToString();
				if (Name != File.PackageName && Packages.Contains(Name))
				{
					References.Add(Name);
				}
			}
			if (References.Num() > 0)
			{
				Input.ReferencesByPackage.Add(File.PackageName, MoveTemp(References));
			}
		}

		// Tasks: Jira first, then the browser's, without the ones already listed.
		const TSharedRef<FJiraTaskSource> Jira = Module.GetJiraSource();
		const TArray<FChangelistSuggestion> JiraSuggestions = Jira->GetSuggestions();
		for (int32 Index = 0; Index < Jira->GetIssues().Num(); ++Index)
		{
			const FJiraIssue& Issue = Jira->GetIssues()[Index];
			// GetSuggestions returns one entry per issue, in the same order.
			Input.Tasks.Add({ Issue.Key, Issue.Summary, JiraSuggestions[Index].InsertText, true });
		}
		for (const FBrowserTask& Task : Module.GetBrowserScanner()->GetTasks())
		{
			if (!Input.Tasks.ContainsByPredicate([&Task](const FAutoTask& Other) { return Other.Id == Task.Id; }))
			{
				Input.Tasks.Add({ Task.Id, Task.Title, Task.FormatInsertText(), Task.bOpenTab });
			}
		}
		if (!Settings->TaskIdPattern.IsEmpty())
		{
			FRegexMatcher Matcher(FRegexPattern(Settings->TaskIdPattern), ExistingText);
			Input.bHasTask = Matcher.FindNext();
		}

		if (Settings->bAutoIncludeAISessions)
		{
			TArray<FAISession> Sessions = Log->GetManualSessions();
			Sessions.Append(AIActivity::ReadNotes(GetDefault<UChangeDescriptionGeneratorSettings>()->AIHistoryDays));
			Sessions.Append(Module.GetAIScanner()->GetSessions());
			Input.AILines = AIActivity::DescribeSessionsTouching(Files, Sessions, *Log);
		}
		return Input;
	}
}
