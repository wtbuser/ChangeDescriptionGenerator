#include "ChangeDescriptionGeneratorSettings.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGeneratorSettings"

UChangeDescriptionGeneratorProjectSettings::UChangeDescriptionGeneratorProjectSettings()
{
	Categories = {
		FChangeDescriptionGeneratorCategory(TEXT("Department"),
			{ TEXT("Art"), TEXT("Animation"), TEXT("Audio"), TEXT("Design"), TEXT("Engineering"), TEXT("Level Design"),
			  TEXT("Lighting"), TEXT("UI"), TEXT("VFX"), TEXT("QA"), TEXT("Build") },
			TEXT("[{0}] ")),
		FChangeDescriptionGeneratorCategory(TEXT("Bug Status"),
			{ TEXT("Fixed"), TEXT("Partial fix"), TEXT("WIP"), TEXT("Needs verification"), TEXT("Regression fix"),
			  TEXT("Workaround"), TEXT("Cannot reproduce"), TEXT("Won't fix") },
			TEXT("{0}: ")),
		FChangeDescriptionGeneratorCategory(TEXT("Change Type"),
			{ TEXT("Feature"), TEXT("Bug fix"), TEXT("Polish"), TEXT("Optimization"), TEXT("Refactor"), TEXT("Cleanup"),
			  TEXT("Content update"), TEXT("Integration") },
			TEXT("{0}: ")),
		FChangeDescriptionGeneratorCategory(TEXT("Tags"),
			{ TEXT("#review"), TEXT("#rb none"), TEXT("#jira none"), TEXT("#preflight"), TEXT("#tests"), TEXT("#lockdown") },
			TEXT("\n{0}")),
	};

	TrackerPatterns = {
		FChangeDescriptionGeneratorTrackerPattern(TEXT("Jira"), TEXT("/browse/([A-Z][A-Z0-9_]+-[0-9]+)"), TEXT("{id} ")),
		FChangeDescriptionGeneratorTrackerPattern(TEXT("Jira"), TEXT("[?&]selectedIssue=([A-Z][A-Z0-9_]+-[0-9]+)"), TEXT("{id} ")),
		FChangeDescriptionGeneratorTrackerPattern(TEXT("Azure DevOps"), TEXT("/_workitems/edit/([0-9]+)"), TEXT("#{id} ")),
		FChangeDescriptionGeneratorTrackerPattern(TEXT("GitHub"), TEXT("github\\.com/[^/]+/[^/]+/issues/([0-9]+)"), TEXT("#{id} ")),
		FChangeDescriptionGeneratorTrackerPattern(TEXT("GitLab"), TEXT("/-/issues/([0-9]+)"), TEXT("#{id} ")),
		FChangeDescriptionGeneratorTrackerPattern(TEXT("Linear"), TEXT("linear\\.app/[^/]+/issue/([A-Z][A-Z0-9]+-[0-9]+)"), TEXT("{id} ")),
		FChangeDescriptionGeneratorTrackerPattern(TEXT("YouTrack"), TEXT("youtrack[^/]*/(?:[^?#]*/)?issue/([A-Z][A-Z0-9_]+-[0-9]+)"), TEXT("{id} ")),
		FChangeDescriptionGeneratorTrackerPattern(TEXT("ShotGrid"), TEXT("(?:shotgrid\\.autodesk\\.com|shotgunstudio\\.com)/detail/(?:Task|Ticket|Bug)/([0-9]+)"), TEXT("Task {id} ")),
	};

	// Examples, only used once "Enable Path Rules" is turned on.
	auto MakeRule = [](const TCHAR* Name, const TCHAR* Pattern, const TCHAR* Tag)
	{
		FChangeDescriptionGeneratorPathRule Rule;
		Rule.Name = Name;
		Rule.PathPatterns.Add(Pattern);
		Rule.DescriptionPrefix = FString::Printf(TEXT("[%s] "), Tag);
		Rule.ChangelistKeyword = FString::Printf(TEXT("[%s]"), Tag);
		return Rule;
	};
	PathRules = {
		MakeRule(TEXT("Audio"), TEXT("/Game/Audio/*"), TEXT("Audio")),
		MakeRule(TEXT("Animation"), TEXT("/Game/Animation*"), TEXT("Animation")),
		MakeRule(TEXT("UI"), TEXT("/Game/UI/*"), TEXT("UI")),
		MakeRule(TEXT("VFX"), TEXT("/Game/VFX/*"), TEXT("VFX")),
		MakeRule(TEXT("Code"), TEXT("*/Source/*"), TEXT("Engineering")),
		MakeRule(TEXT("Config"), TEXT("*.ini"), TEXT("Engineering")),
	};
}

UChangeDescriptionGeneratorSettings::UChangeDescriptionGeneratorSettings()
{
}

#if WITH_EDITOR
FText UChangeDescriptionGeneratorProjectSettings::GetSectionText() const
{
	return LOCTEXT("ProjectSectionText", "Change Description Generator");
}

FText UChangeDescriptionGeneratorSettings::GetSectionText() const
{
	return LOCTEXT("UserSectionText", "Change Description Generator");
}
#endif

#undef LOCTEXT_NAMESPACE
