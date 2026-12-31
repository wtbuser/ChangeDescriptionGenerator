#include "ChangelistAutoDescription.h"

#include "AIActivity.h"
#include "ChangeDescriptionGeneratorModule.h"
#include "ChangelistOperations.h"
#include "SChangelistDescriptionEditor.h"
#include "Editor.h"
#include "Engine/StaticMeshActor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace AutoDescriptionTest
{
	static constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	static FChangelistFile MakeAsset(const FString& PackageName, EChangelistFileKind Kind)
	{
		FChangelistFile File;
		File.PackageName = PackageName;
		File.Filename = TEXT("C:/Project/Content") + PackageName.RightChop(5) + TEXT(".uasset");
		File.DisplayName = PackageName;
		File.ShortName = FPaths::GetCleanFilename(PackageName);
		File.Kind = Kind;
		return File;
	}

	static FChangelistFile MakeSource(const FString& Path, EChangelistFileKind Kind)
	{
		FChangelistFile File;
		File.Filename = TEXT("C:/Project/") + Path;
		File.DisplayName = Path;
		File.ShortName = FPaths::GetCleanFilename(Path);
		File.Kind = Kind;
		return File;
	}

	static FChangelistFile MakeActor(const FString& Label, EChangelistFileKind Kind)
	{
		FChangelistFile File = MakeAsset(TEXT("/Game/__ExternalActors__/Maps/Arena/A/BC/") + Label, Kind);
		File.bIsExternalActor = true;
		File.ActorLabel = Label;
		File.LevelPackageName = TEXT("/Game/Maps/Arena");
		return File;
	}

	static FAutoDescriptionInput MakeInput()
	{
		FAutoDescriptionInput Input;
		Input.Departments = { TEXT("Art"), TEXT("Engineering"), TEXT("Level Design") };
		return Input;
	}

	/** A door Blueprint using a mesh, which uses a material, which uses two textures. */
	static FAutoDescriptionInput MakeDoor(EChangelistFileKind BlueprintKind)
	{
		FAutoDescriptionInput Input = MakeInput();
		Input.Files = {
			MakeAsset(TEXT("/Game/Props/T_Door_D"), EChangelistFileKind::Added),
			MakeAsset(TEXT("/Game/Props/T_Door_N"), EChangelistFileKind::Added),
			MakeAsset(TEXT("/Game/Props/M_Door"), EChangelistFileKind::Added),
			MakeAsset(TEXT("/Game/Props/SM_Door"), EChangelistFileKind::Added),
			MakeAsset(TEXT("/Game/Props/BP_Door"), BlueprintKind),
		};
		Input.ReferencesByPackage.Add(TEXT("/Game/Props/BP_Door"), { TEXT("/Game/Props/SM_Door") });
		Input.ReferencesByPackage.Add(TEXT("/Game/Props/SM_Door"), { TEXT("/Game/Props/M_Door") });
		Input.ReferencesByPackage.Add(TEXT("/Game/Props/M_Door"), { TEXT("/Game/Props/T_Door_D"), TEXT("/Game/Props/T_Door_N") });
		return Input;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoDescriptionRankingTest, "ChangeDescriptionGenerator.Auto.Ranking", AutoDescriptionTest::Flags)
bool FAutoDescriptionRankingTest::RunTest(const FString& Parameters)
{
	using namespace AutoDescriptionTest;
	using ChangeDescriptionGenerator::DraftDescription;

	TestEqual(TEXT("No files"), DraftDescription(MakeInput()), FString());
	TestEqual(TEXT("Supporting assets fold into the Blueprint"), DraftDescription(MakeDoor(EChangelistFileKind::Added)),
		FString(TEXT("Added BP_Door (+1 mesh, 1 material, 2 textures).")));

	// References in a circle must not hang or lose anything.
	FAutoDescriptionInput Circle = MakeDoor(EChangelistFileKind::Added);
	Circle.ReferencesByPackage.Add(TEXT("/Game/Props/T_Door_D"), { TEXT("/Game/Props/BP_Door"), TEXT("/Game/Props/T_Door_N") });
	TestEqual(TEXT("Circular references"), DraftDescription(Circle), FString(TEXT("Added BP_Door (+1 mesh, 1 material, 2 textures).")));

	FAutoDescriptionInput Edited = MakeDoor(EChangelistFileKind::CheckedOut);
	Edited.EditsByPackage.Add(TEXT("/Game/Props/BP_Door"), { { TEXT("Add Variable"), 3 }, { TEXT("Compile Blueprint"), 9 } });
	TestEqual(TEXT("Edits are named, vague ones aren't"), DraftDescription(Edited),
		FString(TEXT("Updated BP_Door (add Variable; +1 mesh, 1 material, 2 textures).")));

	FAutoDescriptionInput Bulk = MakeInput();
	for (int32 Index = 0; Index < 24; ++Index)
	{
		Bulk.Files.Add(MakeAsset(FString::Printf(TEXT("/Game/Props/Rocks/T_Rock_%d"), Index), EChangelistFileKind::CheckedOut));
	}
	TestEqual(TEXT("Bulk edits collapse"), DraftDescription(Bulk), FString(TEXT("[Art] Updated 24 textures in Props/Rocks.")));

	FAutoDescriptionInput Code = MakeInput();
	Code.Files = { MakeSource(TEXT("Source/Public/Door.h"), EChangelistFileKind::CheckedOut), MakeSource(TEXT("Source/Private/Door.cpp"), EChangelistFileKind::CheckedOut) };
	TestEqual(TEXT("Header and source are one"), DraftDescription(Code), FString(TEXT("[Engineering] Updated Door.")));

	FAutoDescriptionInput Elsewhere = MakeInput();
	Elsewhere.Files = { MakeSource(TEXT("../Other/Content/WBP_HUD.uasset"), EChangelistFileKind::CheckedOut) };
	Elsewhere.Departments.Add(TEXT("UI"));
	TestEqual(TEXT("Asset of another project"), DraftDescription(Elsewhere), FString(TEXT("[UI] Updated WBP_HUD.")));

	FAutoDescriptionInput Many = MakeInput();
	for (const TCHAR* Name : { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D"), TEXT("E"), TEXT("F") })
	{
		Many.Files.Add(MakeAsset(FString(TEXT("/Game/Logic/BP_")) + Name, EChangelistFileKind::CheckedOut));
	}
	TestEqual(TEXT("Too many names"), DraftDescription(Many), FString(TEXT("Updated BP_A, BP_B, BP_C, BP_D and 2 more Blueprints.")));

	FAutoDescriptionInput Move = MakeInput();
	Move.Files = { MakeAsset(TEXT("/Game/Old/SM_Rock"), EChangelistFileKind::CheckedOut), MakeAsset(TEXT("/Game/Props/SM_Rock"), EChangelistFileKind::Added) };
	Move.ClassByPackage.Add(TEXT("/Game/Old/SM_Rock"), TEXT("ObjectRedirector"));
	TestEqual(TEXT("Add plus redirector is a move"), DraftDescription(Move), FString(TEXT("[Art] Moved SM_Rock to Props.")));
	Move.Files[0].Kind = EChangelistFileKind::Deleted;
	Move.ClassByPackage.Reset();
	TestEqual(TEXT("Add plus delete is a move"), DraftDescription(Move), FString(TEXT("[Art] Moved SM_Rock to Props.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoDescriptionLevelTest, "ChangeDescriptionGenerator.Auto.Levels", AutoDescriptionTest::Flags)
bool FAutoDescriptionLevelTest::RunTest(const FString& Parameters)
{
	using namespace AutoDescriptionTest;
	using ChangeDescriptionGenerator::DraftDescription;

	FAutoDescriptionInput Input = MakeInput();
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Input.Files.Add(MakeActor(FString::Printf(TEXT("Crate_%d"), Index), EChangelistFileKind::CheckedOut));
		Input.EditsByPackage.Add(Input.Files.Last().PackageName, { { TEXT("Move Actors"), 2 } });
	}
	Input.Files.Add(MakeActor(TEXT("BP_Door_12"), EChangelistFileKind::Added));
	Input.Files.Add(MakeAsset(TEXT("/Game/Props/BP_Door"), EChangelistFileKind::Added));
	TestEqual(TEXT("Level first"), DraftDescription(Input), FString(TEXT("[Level Design] Arena: moved 12 actors, added BP_Door_12.\nAdded BP_Door.")));

	// One actor with an unknown history: "moved" would be a guess.
	Input.EditsByPackage.Remove(Input.Files[3].PackageName);
	TestTrue(TEXT("Unknown edits aren't called moves"), DraftDescription(Input).Contains(TEXT("Arena: edited 12 actors")));

	FAutoDescriptionInput Deleted = MakeInput();
	Deleted.Files.Add(MakeActor(TEXT("deleted actor"), EChangelistFileKind::Deleted));
	TestEqual(TEXT("No stand-in labels"), DraftDescription(Deleted), FString(TEXT("[Level Design] Arena: deleted 1 actor.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoDescriptionContextTest, "ChangeDescriptionGenerator.Auto.TasksAndTags", AutoDescriptionTest::Flags)
bool FAutoDescriptionContextTest::RunTest(const FString& Parameters)
{
	using namespace AutoDescriptionTest;
	using ChangeDescriptionGenerator::DraftDescription;

	const FAutoTask Door = { TEXT("PROJ-1"), TEXT("Player gets stuck in the door"), TEXT("PROJ-1 "), true };
	const FAutoTask Rock = { TEXT("PROJ-2"), TEXT("Rocks look too shiny"), TEXT("PROJ-2 "), true };
	FAutoDescriptionInput Input = MakeDoor(EChangelistFileKind::Added);
	Input.Tasks = { Rock, Door };
	TestTrue(TEXT("Clear task"), DraftDescription(Input).StartsWith(TEXT("PROJ-1 Added BP_Door")));

	Input.Tasks.Add({ TEXT("PROJ-3"), TEXT("Door sound missing"), TEXT("PROJ-3 "), true });
	TestTrue(TEXT("Two candidates: no task"), DraftDescription(Input).StartsWith(TEXT("Added BP_Door")));

	Input.Tasks = { Door };
	Input.Tasks[0].bCurrent = false;
	TestTrue(TEXT("One shared word isn't enough for an old page"), DraftDescription(Input).StartsWith(TEXT("Added BP_Door")));

	Input.Tasks[0].bCurrent = true;
	Input.bHasTask = true;
	TestTrue(TEXT("Task already written"), DraftDescription(Input).StartsWith(TEXT("Added BP_Door")));

	FAutoDescriptionInput Art = MakeInput();
	Art.Files = { MakeAsset(TEXT("/Game/Props/SM_Rock"), EChangelistFileKind::Added) };
	TestEqual(TEXT("Department"), DraftDescription(Art), FString(TEXT("[Art] Added SM_Rock.")));
	Art.ExistingText = TEXT("[Engineering] ");
	TestEqual(TEXT("Department already written"), DraftDescription(Art), FString(TEXT("Added SM_Rock.")));
	Art.ExistingText.Reset();
	Art.Departments = { TEXT("Engineering") };
	TestEqual(TEXT("Department the project doesn't have"), DraftDescription(Art), FString(TEXT("Added SM_Rock.")));
	Art.RulePrefix = TEXT("[Environment] ");
	Art.AILines = { TEXT("AI-assisted (Claude Code): Add a rock ") };
	TestEqual(TEXT("Path rule and AI session"), DraftDescription(Art), FString(TEXT("[Environment] Added SM_Rock.\nAI-assisted (Claude Code): Add a rock")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoDescriptionMergeTest, "ChangeDescriptionGenerator.Auto.Merge", AutoDescriptionTest::Flags)
bool FAutoDescriptionMergeTest::RunTest(const FString& Parameters)
{
	using ChangeDescriptionGenerator::MergeDraft;
	const FString Draft = TEXT("Added B.\nUpdated C.");
	TestEqual(TEXT("Empty"), MergeDraft(FString(), FString(), Draft), Draft);
	TestEqual(TEXT("After a tag"), MergeDraft(TEXT("[Audio] "), FString(), Draft), TEXT("[Audio] ") + Draft);
	TestEqual(TEXT("After the user's text"), MergeDraft(TEXT("My text"), FString(), Draft), TEXT("My text\n") + Draft);
	TestEqual(TEXT("Unedited draft is replaced"), MergeDraft(TEXT("Mine\r\nAdded A.\r\nMore"), TEXT("Added A."), Draft), TEXT("Mine\n") + Draft + TEXT("\nMore"));
	TestEqual(TEXT("Edited draft is kept"), MergeDraft(TEXT("Added A!"), TEXT("Added A."), Draft), TEXT("Added A!\n") + Draft);
	TestEqual(TEXT("Remove"), ChangeDescriptionGenerator::RemoveDraft(TEXT("Mine\r\nAdded A."), TEXT("Added A.")), FString(TEXT("Mine\n")));
	return true;
}

/** The button itself: keeps the user's text, and a second click doesn't repeat the draft. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoDescriptionButtonTest, "ChangeDescriptionGenerator.Auto.Button", AutoDescriptionTest::Flags)
bool FAutoDescriptionButtonTest::RunTest(const FString& Parameters)
{
	TArray<FChangelistFile> Files = { AutoDescriptionTest::MakeAsset(TEXT("/Game/__AutoTest__/SM_Rock"), EChangelistFileKind::Added) };
	const TSharedRef<SChangelistDescriptionEditor> Editor = SNew(SChangelistDescriptionEditor)
		.InitialText(TEXT("My note"))
		.OnGetFiles_Lambda([&Files]() { return Files; });

	// Auto is the only plain button; the others are drop-downs.
	TSharedPtr<SButton> Button;
	TFunction<void(const TSharedRef<SWidget>&)> Visit = [&Visit, &Button](const TSharedRef<SWidget>& Widget)
	{
		if (!Button && Widget->GetType() == TEXT("SButton"))
		{
			Button = StaticCastSharedRef<SButton>(Widget);
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			Visit(Children->GetChildAt(Index));
		}
	};
	Visit(Editor);
	if (!TestTrue(TEXT("Found the button"), Button.IsValid()))
	{
		return false;
	}

	Button->SimulateClick();
	const FString First = Editor->GetDescription().Replace(TEXT("\r\n"), TEXT("\n"));
	TestTrue(TEXT("Keeps the note, adds the draft"), First.StartsWith(TEXT("My note\n")) && First.Contains(TEXT("Added SM_Rock.")));
	Button->SimulateClick();
	TestEqual(TEXT("Second click changes nothing"), Editor->GetDescription().Replace(TEXT("\r\n"), TEXT("\n")), First);
	Files.Add(AutoDescriptionTest::MakeAsset(TEXT("/Game/__AutoTest__/BP_Door"), EChangelistFileKind::Added));
	Button->SimulateClick();
	const FString Updated = Editor->GetDescription();
	TestTrue(TEXT("The draft is updated in place"), Updated.StartsWith(TEXT("My note")) && Updated.Contains(TEXT("Added BP_Door, SM_Rock.")) && !Updated.Contains(TEXT("Added SM_Rock.")));
	return true;
}

/** Gather Missing Dependencies ignored every file when the project folder was compared with a doubled slash. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInProjectTest, "ChangeDescriptionGenerator.Dependencies.InProject", AutoDescriptionTest::Flags)
bool FInProjectTest::RunTest(const FString& Parameters)
{
	using ChangeDescriptionGenerator::IsInProject;
	TestTrue(TEXT("Project content"), IsInProject(FPaths::ProjectContentDir() / TEXT("Props/SM_Rock.uasset")));
	TestTrue(TEXT("Project plugin"), IsInProject(FPaths::ProjectPluginsDir() / TEXT("Some/Content/SM_Rock.uasset")));
	TestFalse(TEXT("Engine content"), IsInProject(FPaths::EngineContentDir() / TEXT("BasicShapes/Cube.uasset")));
	FString Sibling = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	Sibling.RemoveFromEnd(TEXT("/"));
	TestFalse(TEXT("A folder whose name starts the same"), IsInProject(Sibling + TEXT("2/Content/SM_Rock.uasset")));
	return true;
}

/** The editor's own transactions must reach the package they changed, and undo must take them back. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoDescriptionUndoTest, "ChangeDescriptionGenerator.Auto.UndoHistory", AutoDescriptionTest::Flags)
bool FAutoDescriptionUndoTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FAIActivityLog> Log = FChangeDescriptionGeneratorModule::Get().GetAIActivityLog();
	const FString PackageName = TEXT("/Game/__AutoDescriptionTest__");
	UPackage* Package = CreatePackage(*PackageName);
	AStaticMeshActor* Actor = NewObject<AStaticMeshActor>(Package, NAME_None, RF_Transactional);
	Log->ForgetPackageEdits(PackageName);
	{
		const FScopedTransaction Transaction(FText::FromString(TEXT("Move Test Actor")));
		Actor->Modify();
		Actor->Tags.Add(TEXT("Moved"));
	}
	TestEqual(TEXT("Recorded for the package"), Log->GetPackageEdits(PackageName).FindRef(TEXT("Move Test Actor")), 1);
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undone"), Log->GetPackageEdits(PackageName).Num(), 0);
	GEditor->RedoTransaction();
	TestEqual(TEXT("Redone"), Log->GetPackageEdits(PackageName).Num(), 1);
	GEditor->UndoTransaction();
	Log->ForgetPackageEdits(PackageName);
	TestEqual(TEXT("Forgotten"), Log->GetPackageEdits(PackageName).Num(), 0);
	Package->SetDirtyFlag(false);
	Actor->MarkAsGarbage();
	return true;
}

#endif
