#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"

/** A Jira issue returned by the configured query. */
struct FJiraIssue
{
	FString Key;
	FString Summary;
	FString Status;
	FString Type;
	FString Url;
};

/**
 * Lists the user's Jira issues (Project Settings: Jira Url and Jira Query; Editor Preferences: Jira User and Jira Token).
 * Works with Jira Cloud (REST API v3, email + API token) and Jira Data Center / Server (REST API v2, personal access
 * token or user name + password). Results are cached for a minute.
 */
class FJiraTaskSource : public TSharedFromThis<FJiraTaskSource>
{
public:
	/** Jira Url and a token are set. */
	static bool IsConfigured();

	/** Starts a query unless one is running, or the last one finished less than MinInterval seconds ago. */
	void RequestRefresh(double MinInterval = 60.0);

	bool IsLoading() const { return bLoading; }
	const FString& GetStatus() const { return Status; }
	const TArray<FJiraIssue>& GetIssues() const { return Issues; }

	TArray<FChangelistSuggestion> GetSuggestions() const;

private:
	bool bLoading = false;
	double LastRefreshTime = 0.0;
	FString Status;
	TArray<FJiraIssue> Issues;
};
