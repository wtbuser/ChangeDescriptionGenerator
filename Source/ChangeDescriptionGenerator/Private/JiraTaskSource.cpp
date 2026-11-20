#include "JiraTaskSource.h"

#include "ChangeDescriptionGeneratorSettings.h"
#include "ChangelistOperations.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/Base64.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace JiraTaskSourcePrivate
{
	static FString GetBaseUrl()
	{
		FString Url = GetDefault<UChangeDescriptionGeneratorProjectSettings>()->JiraUrl.TrimStartAndEnd();
		while (Url.EndsWith(TEXT("/")))
		{
			Url.LeftChopInline(1);
		}
		if (!Url.IsEmpty() && !Url.Contains(TEXT("://")))
		{
			Url = TEXT("https://") + Url;
		}
		return Url;
	}

	static bool IsCloud(const FString& BaseUrl)
	{
		return BaseUrl.Contains(TEXT(".atlassian.net"), ESearchCase::IgnoreCase) || BaseUrl.Contains(TEXT(".jira.com"), ESearchCase::IgnoreCase);
	}
}

bool FJiraTaskSource::IsConfigured()
{
	return !JiraTaskSourcePrivate::GetBaseUrl().IsEmpty() && !GetDefault<UChangeDescriptionGeneratorSettings>()->JiraToken.IsEmpty();
}

void FJiraTaskSource::RequestRefresh(double MinInterval)
{
	using namespace JiraTaskSourcePrivate;

	if (!IsConfigured())
	{
		Issues.Reset();
		Status = GetBaseUrl().IsEmpty()
			? TEXT("Jira is not set up for this project (Project Settings > Plugins > Change Description Generator > Jira Url).")
			: TEXT("Enter your Jira token in Editor Preferences > Plugins > Change Description Generator > Jira.");
		return;
	}
	if (bLoading || (LastRefreshTime > 0.0 && FPlatformTime::Seconds() - LastRefreshTime < MinInterval))
	{
		return;
	}

	const UChangeDescriptionGeneratorProjectSettings* ProjectSettings = GetDefault<UChangeDescriptionGeneratorProjectSettings>();
	const UChangeDescriptionGeneratorSettings* UserSettings = GetDefault<UChangeDescriptionGeneratorSettings>();
	const FString BaseUrl = GetBaseUrl();
	const bool bCloud = IsCloud(BaseUrl);
	const FString Query = UserSettings->JiraQueryOverride.IsEmpty() ? ProjectSettings->JiraQuery : UserSettings->JiraQueryOverride;

	// Jira Cloud replaced /rest/api/2/search with /rest/api/3/search/jql; Data Center still uses the v2 endpoint.
	const FString Url = FString::Printf(TEXT("%s/rest/api/%s?jql=%s&fields=summary,status,issuetype&maxResults=%d"),
		*BaseUrl,
		bCloud ? TEXT("3/search/jql") : TEXT("2/search"),
		*FGenericPlatformHttp::UrlEncode(Query),
		FMath::Clamp(ProjectSettings->JiraMaxIssues, 1, 100));

	const FString User = UserSettings->JiraUser.TrimStartAndEnd();
	const FString Token = UserSettings->JiraToken.TrimStartAndEnd();
	// Cloud: email + API token. Data Center: a personal access token alone (Bearer), or user name + password.
	const FString Authorization = User.IsEmpty()
		? TEXT("Bearer ") + Token
		: TEXT("Basic ") + FBase64::Encode(User + TEXT(":") + Token);

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Url);
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("Authorization"), Authorization);
	Request->SetTimeout(15.f);

	bLoading = true;
	TWeakPtr<FJiraTaskSource> WeakSelf = AsShared();
	Request->OnProcessRequestComplete().BindLambda([WeakSelf, BaseUrl](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
	{
		TSharedPtr<FJiraTaskSource> This = WeakSelf.Pin();
		if (!This)
		{
			return;
		}
		This->bLoading = false;
		This->LastRefreshTime = FPlatformTime::Seconds();

		if (!bConnected || !Response.IsValid())
		{
			This->Status = FString::Printf(TEXT("Could not reach %s."), *BaseUrl);
			return;
		}

		const int32 Code = Response->GetResponseCode();
		if (Code == 401 || Code == 403)
		{
			This->Status = TEXT("Jira refused the credentials. Check Jira User and Jira Token in Editor Preferences.");
			return;
		}
		if (Code < 200 || Code >= 300)
		{
			This->Status = FString::Printf(TEXT("Jira answered %d. Check Jira Url and Jira Query in Project Settings."), Code);
			return;
		}

		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
		const TArray<TSharedPtr<FJsonValue>>* IssueValues = nullptr;
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || !Root->TryGetArrayField(TEXT("issues"), IssueValues))
		{
			This->Status = TEXT("Jira's answer could not be read.");
			return;
		}

		This->Issues.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *IssueValues)
		{
			const TSharedPtr<FJsonObject> IssueObject = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!IssueObject.IsValid())
			{
				continue;
			}
			FJiraIssue Issue;
			IssueObject->TryGetStringField(TEXT("key"), Issue.Key);
			const TSharedPtr<FJsonObject>* Fields = nullptr;
			if (IssueObject->TryGetObjectField(TEXT("fields"), Fields) && Fields && Fields->IsValid())
			{
				(*Fields)->TryGetStringField(TEXT("summary"), Issue.Summary);
				const TSharedPtr<FJsonObject>* StatusObject = nullptr;
				if ((*Fields)->TryGetObjectField(TEXT("status"), StatusObject) && StatusObject && StatusObject->IsValid())
				{
					(*StatusObject)->TryGetStringField(TEXT("name"), Issue.Status);
				}
				const TSharedPtr<FJsonObject>* TypeObject = nullptr;
				if ((*Fields)->TryGetObjectField(TEXT("issuetype"), TypeObject) && TypeObject && TypeObject->IsValid())
				{
					(*TypeObject)->TryGetStringField(TEXT("name"), Issue.Type);
				}
			}
			Issue.Url = BaseUrl + TEXT("/browse/") + Issue.Key;
			if (!Issue.Key.IsEmpty())
			{
				This->Issues.Add(MoveTemp(Issue));
			}
		}
		This->Status = FString::Printf(TEXT("%d Jira issue(s)."), This->Issues.Num());
	});
	Request->ProcessRequest();
}

TArray<FChangelistSuggestion> FJiraTaskSource::GetSuggestions() const
{
	FString Format = GetDefault<UChangeDescriptionGeneratorProjectSettings>()->JiraInsertFormat;
	if (Format.IsEmpty())
	{
		Format = TEXT("{id} ");
	}
	Format.ReplaceInline(TEXT("\\n"), TEXT("\n"));

	TArray<FChangelistSuggestion> Result;
	for (const FJiraIssue& Issue : Issues)
	{
		FString Insert = Format;
		Insert.ReplaceInline(TEXT("{id}"), *Issue.Key);
		Insert.ReplaceInline(TEXT("{title}"), *Issue.Summary);
		Insert.ReplaceInline(TEXT("{status}"), *Issue.Status);
		Insert.ReplaceInline(TEXT("{type}"), *Issue.Type);
		Insert.ReplaceInline(TEXT("{url}"), *Issue.Url);

		FChangelistSuggestion& Suggestion = Result.AddDefaulted_GetRef();
		Suggestion.Label = FString::Printf(TEXT("%s  [%s]  %s"), *Issue.Key, *Issue.Status, *ChangeDescriptionGenerator::FirstLine(Issue.Summary, 70));
		Suggestion.Tooltip = FString::Printf(TEXT("%s\n%s, %s\n%s"), *Issue.Summary, *Issue.Type, *Issue.Status, *Issue.Url);
		Suggestion.InsertText = Insert;
		Suggestion.AltInsertText = Issue.Url + TEXT(" ");
		Suggestion.Section = TEXT("Assigned to me (Jira)");
	}
	return Result;
}
