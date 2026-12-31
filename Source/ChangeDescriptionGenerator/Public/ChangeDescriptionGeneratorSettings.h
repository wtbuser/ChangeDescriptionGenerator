#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPath.h"
#include "ChangeDescriptionGeneratorSettings.generated.h"

/** A button below the changelist description that drops down a list of words to insert, e.g. departments. */
USTRUCT()
struct CHANGEDESCRIPTIONGENERATOR_API FChangeDescriptionGeneratorCategory
{
	GENERATED_BODY()

	FChangeDescriptionGeneratorCategory() = default;
	FChangeDescriptionGeneratorCategory(const FString& InName, const TArray<FString>& InEntries, const FString& InInsertFormat)
		: Name(InName), Entries(InEntries), InsertFormat(InInsertFormat)
	{
	}

	/** Label of the button. */
	UPROPERTY(EditAnywhere, Category = "Category")
	FString Name;

	/** The entries listed in the drop-down. */
	UPROPERTY(EditAnywhere, Category = "Category")
	TArray<FString> Entries;

	/** What is inserted in the description. {0} is replaced by the entry, e.g. "[{0}] " gives "[Art] ". */
	UPROPERTY(EditAnywhere, Category = "Category")
	FString InsertFormat = TEXT("{0} ");

	UPROPERTY(EditAnywhere, Category = "Category")
	bool bEnabled = true;
};

/** Recognizes a task or bug in a browser URL, e.g. a Jira issue. */
USTRUCT()
struct CHANGEDESCRIPTIONGENERATOR_API FChangeDescriptionGeneratorTrackerPattern
{
	GENERATED_BODY()

	FChangeDescriptionGeneratorTrackerPattern() = default;
	FChangeDescriptionGeneratorTrackerPattern(const FString& InName, const FString& InUrlPattern, const FString& InInsertFormat)
		: Name(InName), UrlPattern(InUrlPattern), InsertFormat(InInsertFormat)
	{
	}

	/** Shown next to each task found, e.g. "Jira". */
	UPROPERTY(EditAnywhere, Category = "Tracker")
	FString Name;

	/** Regular expression matched against each URL. The first capture group is the task id, e.g. /browse/([A-Z]+-[0-9]+). */
	UPROPERTY(EditAnywhere, Category = "Tracker")
	FString UrlPattern;

	/** What is inserted in the description. {id}, {title}, {url} and {tracker} are replaced. Shift-click inserts the URL. */
	UPROPERTY(EditAnywhere, Category = "Tracker")
	FString InsertFormat = TEXT("{id} ");

	UPROPERTY(EditAnywhere, Category = "Tracker")
	bool bEnabled = true;
};

/** Suggests a department and a changelist for files under some paths. Only suggests: files are never moved by a rule. */
USTRUCT()
struct CHANGEDESCRIPTIONGENERATOR_API FChangeDescriptionGeneratorPathRule
{
	GENERATED_BODY()

	/** Shown as the reason a changelist is suggested, e.g. "Audio". */
	UPROPERTY(EditAnywhere, Category = "Rule")
	FString Name;

	/** Wildcards matched against the package name and the full path, e.g. "/Game/Audio/*" or "*.wav". */
	UPROPERTY(EditAnywhere, Category = "Rule")
	TArray<FString> PathPatterns;

	/** Put at the start of a new changelist's description when the files match, e.g. "[Audio] ". */
	UPROPERTY(EditAnywhere, Category = "Rule")
	FString DescriptionPrefix;

	/** A pending changelist whose description contains this text is suggested first, e.g. "[Audio]". */
	UPROPERTY(EditAnywhere, Category = "Rule")
	FString ChangelistKeyword;

	UPROPERTY(EditAnywhere, Category = "Rule")
	bool bEnabled = true;
};

UENUM()
enum class EChangeDescriptionGeneratorBrowserAccess : uint8
{
	/** Ask the first time the Tasks & Bugs button is opened. */
	Ask,
	/** Read the open tabs and recent history of the browsers on this machine. */
	Allowed,
	/** Never read the browsers. */
	Off,
};

UENUM()
enum class EChangeDescriptionGeneratorAIAccess : uint8
{
	/** Ask the first time the AI Changes button is opened. */
	Ask,
	/** Read the local session logs of AI coding tools (Claude Code, Codex CLI). */
	Allowed,
	/** Never read them. AI notes and manual AI sessions still work. */
	Off,
};

UENUM()
enum class EChangeDescriptionGeneratorPromptStyle : uint8
{
	/** Open the changelist window right away. */
	Window,
	/** Show a notification first, with a button that opens the window. */
	Notification,
};

/**
 * Team settings, saved to DefaultEditor.ini so they can be submitted with the project.
 * Project Settings > Plugins > Change Description Generator
 */
UCLASS(Config = Editor, DefaultConfig, meta = (DisplayName = "Change Description Generator"))
class CHANGEDESCRIPTIONGENERATOR_API UChangeDescriptionGeneratorProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UChangeDescriptionGeneratorProjectSettings();

	virtual FName GetContainerName() const override { return TEXT("Project"); }
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
#if WITH_EDITOR
	virtual FText GetSectionText() const override;
#endif

	/** Text a new changelist description starts with. Leave empty to start blank. */
	UPROPERTY(Config, EditAnywhere, Category = "Description", meta = (MultiLine = true))
	FString DescriptionTemplate;

	/** Buttons below the description box, each with its own drop-down list (departments, bug status, tags...). */
	UPROPERTY(Config, EditAnywhere, Category = "Description", meta = (TitleProperty = "Name"))
	TArray<FChangeDescriptionGeneratorCategory> Categories;

	/** Levels listed under "Shipping Levels". */
	UPROPERTY(Config, EditAnywhere, Category = "Shipping Levels", meta = (AllowedClasses = "/Script/Engine.World"))
	TArray<FSoftObjectPath> ShippingLevels;

	/** Also list the maps from Project Settings > Packaging > "List of maps to include in a packaged build", and the game default map. */
	UPROPERTY(Config, EditAnywhere, Category = "Shipping Levels")
	bool bIncludePackagingMaps = true;

	/** How tasks and bugs are recognized in the URLs of browser tabs and history. */
	UPROPERTY(Config, EditAnywhere, Category = "Tasks and Bugs", meta = (TitleProperty = "Name"))
	TArray<FChangeDescriptionGeneratorTrackerPattern> TrackerPatterns;

	/**
	 * Let each user choose to have their browser tabs and history read for tasks and bugs (they are asked first, see
	 * Editor Preferences > Browser Access). Turn off to remove the feature for everyone on the project: browsers are
	 * never read and nobody is asked. Jira issues and the other buttons are not affected.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Tasks and Bugs")
	bool bAllowReadingBrowsers = true;

	/**
	 * Use the path rules below to suggest a changelist and a description prefix for new files. Rules only pick what is
	 * selected first in the window; they never move files or open anything by themselves.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Path Rules")
	bool bEnablePathRules = false;

	UPROPERTY(Config, EditAnywhere, Category = "Path Rules", meta = (TitleProperty = "Name", EditCondition = "bEnablePathRules"))
	TArray<FChangeDescriptionGeneratorPathRule> PathRules;

	/**
	 * Check changelist descriptions against the rules below: live in the Change Description Generator window, and as warnings
	 * in the editor's Submit dialog. Checks never block a submit.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Description Checks")
	bool bCheckDescriptions = false;

	/** Also warn in the Submit dialog (Data Validation step), not only in the Change Description Generator window. */
	UPROPERTY(Config, EditAnywhere, Category = "Description Checks", meta = (EditCondition = "bCheckDescriptions"))
	bool bCheckOnSubmit = true;

	/** Warn when the description doesn't mention a task or bug, as matched by Task Id Pattern. */
	UPROPERTY(Config, EditAnywhere, Category = "Description Checks", meta = (EditCondition = "bCheckDescriptions"))
	bool bRequireTaskId = true;

	/** Regular expression for a task or bug id in a description. The default matches PROJ-123 and #123. */
	UPROPERTY(Config, EditAnywhere, Category = "Description Checks", meta = (EditCondition = "bCheckDescriptions && bRequireTaskId"))
	FString TaskIdPattern = TEXT("(\\b[A-Z][A-Z0-9_]+-[0-9]+\\b|#[0-9]+)");

	/** Warn when the description doesn't contain an entry of each of these categories (by name, e.g. "Department"). */
	UPROPERTY(Config, EditAnywhere, Category = "Description Checks", meta = (EditCondition = "bCheckDescriptions"))
	TArray<FString> RequiredCategories;

	/** Warn when the description is shorter than this (not counting the template). 0 to skip. */
	UPROPERTY(Config, EditAnywhere, Category = "Description Checks", meta = (ClampMin = "0", EditCondition = "bCheckDescriptions"))
	int32 MinimumLength = 10;

	/** Warn when the description is still the unchanged Description Template. */
	UPROPERTY(Config, EditAnywhere, Category = "Description Checks", meta = (EditCondition = "bCheckDescriptions"))
	bool bWarnIfTemplateUnchanged = true;

	/**
	 * In the Submit dialog, when assets of the changelist reference assets that aren't submitted with it (not in source
	 * control yet, or marked for add in another changelist), add a warning saying where each one is and how to pull it
	 * in (Tools > Change Description Generator > Gather Missing Dependencies). The engine's own error only says they
	 * are missing.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Dependencies")
	bool bHintDependenciesOnSubmit = true;

	/**
	 * Your Jira site, e.g. https://studio.atlassian.net (Jira Cloud) or https://jira.studio.com (Jira Data Center).
	 * When set, each user who enters their credentials in Editor Preferences sees their assigned issues under Tasks & Bugs.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Jira")
	FString JiraUrl;

	/** Which issues are listed. */
	UPROPERTY(Config, EditAnywhere, Category = "Jira")
	FString JiraQuery = TEXT("assignee = currentUser() AND statusCategory != Done ORDER BY updated DESC");

	/** What is inserted in the description. {id}, {title}, {status}, {type} and {url} are replaced. */
	UPROPERTY(Config, EditAnywhere, Category = "Jira")
	FString JiraInsertFormat = TEXT("{id} ");

	UPROPERTY(Config, EditAnywhere, Category = "Jira", meta = (ClampMin = "1", ClampMax = "100"))
	int32 JiraMaxIssues = 30;

	/**
	 * What the AI Changes button inserts for a session. {agent} (Claude Code, Codex...), {title} (what was asked),
	 * {files} (code files edited), {assets} (assets touched), {edits} (editor edits during the session) and {time}
	 * are replaced. Shift+click inserts a detailed block instead.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes")
	FString AIInsertFormat = TEXT("AI-assisted ({agent}): {title} ");

	/**
	 * Let the Auto button add a line (in the format above) for the AI sessions that worked on the files. Turn off when
	 * prompts shouldn't end up in descriptions unless someone picks them under AI Changes.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes")
	bool bAutoIncludeAISessions = true;
};

/**
 * Personal settings, saved per user.
 * Editor Preferences > Plugins > Change Description Generator
 */
UCLASS(Config = EditorPerProjectUserSettings, meta = (DisplayName = "Change Description Generator"))
class CHANGEDESCRIPTIONGENERATOR_API UChangeDescriptionGeneratorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UChangeDescriptionGeneratorSettings();

	virtual FName GetContainerName() const override { return TEXT("Editor"); }
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
#if WITH_EDITOR
	virtual FText GetSectionText() const override;
#endif

	/**
	 * When files are placed in the default changelist (marked for add, checked out or marked for delete), ask which
	 * changelist they belong to. Needs a source control provider with changelists, such as Perforce.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist")
	bool bPromptForDefaultChangelist = true;

	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist", meta = (EditCondition = "bPromptForDefaultChangelist"))
	EChangeDescriptionGeneratorPromptStyle PromptStyle = EChangeDescriptionGeneratorPromptStyle::Window;

	/** Ask about new files (marked for add). */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist", meta = (EditCondition = "bPromptForDefaultChangelist"))
	bool bCatchAddedFiles = true;

	/** Ask about files that were checked out. */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist", meta = (EditCondition = "bPromptForDefaultChangelist"))
	bool bCatchCheckedOutFiles = true;

	/** Ask about files marked for delete. */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist", meta = (EditCondition = "bPromptForDefaultChangelist"))
	bool bCatchDeletedFiles = true;

	/** Files matching any of these wildcards are left alone, e.g. "*.ini" or "/Game/Developers/*". Matched against the full path and the package name. */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist", meta = (EditCondition = "bPromptForDefaultChangelist"))
	TArray<FString> IgnoredFiles;

	/**
	 * After files are moved to a changelist (or a changelist is created) from the Change Description Generator window,
	 * look for assets they reference that the changelist also needs: not in source control yet, or marked for add in
	 * another changelist. When there are some, a window lists them so they can be pulled in.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist")
	bool bCheckDependenciesAfterMove = true;

	/** Also list softly referenced assets (soft object paths) when gathering dependencies. They start unchecked. */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist")
	bool bIncludeSoftReferences = false;

	/** Wait this long after the last source control change before asking, so files saved together are asked about together. */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist", meta = (ClampMin = "0.0", ForceUnits = "Seconds", EditCondition = "bPromptForDefaultChangelist"))
	float PromptDelay = 1.0f;

	/** Don't interrupt Play In Editor: wait until it ends. */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist", meta = (EditCondition = "bPromptForDefaultChangelist"))
	bool bWaitForPlayInEditorToEnd = true;

	/** Extra buttons below the description box, added to the ones from the project settings. */
	UPROPERTY(Config, EditAnywhere, Category = "Description", meta = (TitleProperty = "Name"))
	TArray<FChangeDescriptionGeneratorCategory> PersonalCategories;

	/** How many recent files, assets, levels and descriptions are remembered. */
	UPROPERTY(Config, EditAnywhere, Category = "Description", meta = (ClampMin = "1", ClampMax = "200"))
	int32 MaxRecentItems = 25;

	/** Ignore the project's path rules: always select the changelist used last. */
	UPROPERTY(Config, EditAnywhere, Category = "Default Changelist")
	bool bIgnorePathRules = false;

	/**
	 * Look for tasks and bugs (see Project Settings > Change Description Generator > Tracker Patterns) in the open tabs and recent
	 * history of the browsers installed on this machine: Chrome, Edge, Brave, Vivaldi, Opera, Chromium and Firefox.
	 * Only URLs matching a tracker pattern are kept. Nothing leaves this machine.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Tasks and Bugs")
	EChangeDescriptionGeneratorBrowserAccess BrowserAccess = EChangeDescriptionGeneratorBrowserAccess::Ask;

	/** How far back the browser history is searched. */
	UPROPERTY(Config, EditAnywhere, Category = "Tasks and Bugs", meta = (ClampMin = "1", ClampMax = "90", ForceUnits = "Days", EditCondition = "BrowserAccess == EChangeDescriptionGeneratorBrowserAccess::Allowed"))
	int32 BrowserHistoryDays = 7;

	/** At most this many tasks are listed. */
	UPROPERTY(Config, EditAnywhere, Category = "Tasks and Bugs", meta = (ClampMin = "1", ClampMax = "500", EditCondition = "BrowserAccess == EChangeDescriptionGeneratorBrowserAccess::Allowed"))
	int32 MaxBrowserTasks = 40;

	/**
	 * Other browser history databases to read: a Chromium "History" file or a Firefox "places.sqlite" file, for browsers
	 * or profiles in unusual places.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Tasks and Bugs", meta = (EditCondition = "BrowserAccess == EChangeDescriptionGeneratorBrowserAccess::Allowed"))
	TArray<FString> AdditionalBrowserHistoryFiles;

	/**
	 * Jira Cloud: the email address of your Atlassian account. Jira Data Center: leave empty to sign in with a personal
	 * access token, or enter your user name to sign in with user name and password.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Jira")
	FString JiraUser;

	/**
	 * Jira Cloud: an API token (https://id.atlassian.com/manage-profile/security/api-tokens).
	 * Jira Data Center: a personal access token (Profile > Personal Access Tokens), or your password.
	 * Saved in plain text in Saved/Config/<Platform>/EditorPerProjectUserSettings.ini, which is never submitted.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Jira", meta = (PasswordField = true))
	FString JiraToken;

	/** Use this query instead of the project's. Leave empty to use the project's. */
	UPROPERTY(Config, EditAnywhere, Category = "Jira")
	FString JiraQueryOverride;

	/**
	 * Read the local session logs of AI coding tools to list what they changed in this project: the prompts, the code
	 * files they edited, and the assets they touched through MCP tools (e.g. an Unreal MCP server). Nothing leaves
	 * this machine. Notes that agents add themselves, and AI sessions you start from the Tools menu, work either way.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes")
	EChangeDescriptionGeneratorAIAccess AIAccess = EChangeDescriptionGeneratorAIAccess::Ask;

	/** Claude Code (terminal, desktop app and IDE extensions): ~/.claude/projects. */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes", meta = (EditCondition = "AIAccess == EChangeDescriptionGeneratorAIAccess::Allowed"))
	bool bReadClaudeCode = true;

	/** OpenAI Codex CLI: ~/.codex/sessions. */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes", meta = (EditCondition = "AIAccess == EChangeDescriptionGeneratorAIAccess::Allowed"))
	bool bReadCodex = true;

	/** How far back AI sessions are listed. */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes", meta = (ClampMin = "1", ClampMax = "60", ForceUnits = "Days"))
	int32 AIHistoryDays = 3;

	/** Claude's folder, when not the default (~/.claude, or $CLAUDE_CONFIG_DIR). */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes", meta = (EditCondition = "AIAccess == EChangeDescriptionGeneratorAIAccess::Allowed && bReadClaudeCode"))
	FString ClaudeConfigDirectory;

	/** Codex's folder, when not the default (~/.codex, or $CODEX_HOME). */
	UPROPERTY(Config, EditAnywhere, Category = "AI Changes", meta = (EditCondition = "AIAccess == EChangeDescriptionGeneratorAIAccess::Allowed && bReadCodex"))
	FString CodexHomeDirectory;
};
