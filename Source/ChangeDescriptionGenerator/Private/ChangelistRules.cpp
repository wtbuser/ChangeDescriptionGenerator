#include "ChangelistRules.h"

#include "ChangeDescriptionGeneratorSettings.h"
#include "Internationalization/Regex.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGenerator"

namespace ChangeDescriptionGenerator
{
	static bool RuleMatchesFile(const FChangeDescriptionGeneratorPathRule& Rule, const FChangelistFile& File)
	{
		for (const FString& Pattern : Rule.PathPatterns)
		{
			if (Pattern.IsEmpty())
			{
				continue;
			}
			if (File.Filename.MatchesWildcard(Pattern)
				|| (!File.PackageName.IsEmpty() && File.PackageName.MatchesWildcard(Pattern))
				// A World Partition actor follows the rules of its level.
				|| (!File.LevelPackageName.IsEmpty() && File.LevelPackageName.MatchesWildcard(Pattern)))
			{
				return true;
			}
		}
		return false;
	}

	TArray<const FChangeDescriptionGeneratorPathRule*> MatchPathRules(const TArray<FChangelistFile>& Files)
	{
		TArray<const FChangeDescriptionGeneratorPathRule*> Result;
		const UChangeDescriptionGeneratorProjectSettings* Settings = GetDefault<UChangeDescriptionGeneratorProjectSettings>();
		if (!Settings->bEnablePathRules || GetDefault<UChangeDescriptionGeneratorSettings>()->bIgnorePathRules)
		{
			return Result;
		}

		for (const FChangeDescriptionGeneratorPathRule& Rule : Settings->PathRules)
		{
			if (!Rule.bEnabled)
			{
				continue;
			}
			for (const FChangelistFile& File : Files)
			{
				if (RuleMatchesFile(Rule, File))
				{
					Result.Add(&Rule);
					break;
				}
			}
		}
		return Result;
	}

	FString GetDescriptionPrefix(const TArray<FChangelistFile>& Files)
	{
		TArray<FString> Prefixes;
		for (const FChangeDescriptionGeneratorPathRule* Rule : MatchPathRules(Files))
		{
			if (!Rule->DescriptionPrefix.IsEmpty())
			{
				Prefixes.AddUnique(Rule->DescriptionPrefix);
			}
		}
		return FString::Join(Prefixes, TEXT(""));
	}

	FChangelistGuess GuessChangelist(const TArray<FChangelistFile>& Files, const TArray<FPendingChangelistInfo>& Changelists, const FString& LastUsedName)
	{
		const TArray<const FChangeDescriptionGeneratorPathRule*> Rules = MatchPathRules(Files);

		TSet<FString> Levels;
		TSet<FString> Folders;
		for (const FChangelistFile& File : Files)
		{
			if (!File.LevelPackageName.IsEmpty())
			{
				Levels.Add(File.LevelPackageName);
			}
			if (!File.bIsExternalActor)
			{
				Folders.Add(FPaths::GetPath(File.Filename));
			}
		}

		FChangelistGuess Best;
		int32 BestScore = 0;
		for (const FPendingChangelistInfo& Changelist : Changelists)
		{
			if (Changelist.bIsDefault)
			{
				continue;
			}

			int32 Score = 0;
			FString Reason;
			for (const FChangeDescriptionGeneratorPathRule* Rule : Rules)
			{
				if (!Rule->ChangelistKeyword.IsEmpty() && Changelist.Description.Contains(Rule->ChangelistKeyword, ESearchCase::IgnoreCase))
				{
					Score += 100;
					if (Reason.IsEmpty())
					{
						Reason = FString::Printf(TEXT("matches the \"%s\" path rule"), *Rule->Name);
					}
				}
			}

			int32 SameLevel = 0;
			int32 SameFolder = 0;
			FString LevelName;
			for (const FChangelistFile& Other : Changelist.Files)
			{
				if (!Other.LevelPackageName.IsEmpty() && Levels.Contains(Other.LevelPackageName))
				{
					++SameLevel;
					LevelName = Other.GetLevelName();
				}
				else if (!Other.bIsExternalActor && Folders.Contains(FPaths::GetPath(Other.Filename)))
				{
					++SameFolder;
				}
			}
			// A few shared files are as good a sign as many; cap so one huge changelist doesn't always win.
			Score += 10 * FMath::Min(SameLevel, 5) + 3 * FMath::Min(SameFolder, 5);
			if (Reason.IsEmpty() && SameLevel > 0)
			{
				Reason = FString::Printf(TEXT("has other changes to %s"), *LevelName);
			}
			else if (Reason.IsEmpty() && SameFolder > 0)
			{
				Reason = TEXT("has files from the same folder");
			}

			if (Score > BestScore)
			{
				BestScore = Score;
				Best.Name = Changelist.Name;
				Best.Reason = Reason;
			}
		}

		if (BestScore == 0 && !LastUsedName.IsEmpty())
		{
			for (const FPendingChangelistInfo& Changelist : Changelists)
			{
				if (!Changelist.bIsDefault && Changelist.Name == LastUsedName)
				{
					Best.Name = LastUsedName;
					Best.Reason = TEXT("used last time");
				}
			}
		}
		return Best;
	}

	TArray<FText> CheckDescription(const FString& Description)
	{
		TArray<FText> Warnings;
		const UChangeDescriptionGeneratorProjectSettings* Settings = GetDefault<UChangeDescriptionGeneratorProjectSettings>();
		if (!Settings->bCheckDescriptions)
		{
			return Warnings;
		}

		const FString Text = Description.TrimStartAndEnd();
		const FString Template = Settings->DescriptionTemplate.TrimStartAndEnd();

		if (Settings->bWarnIfTemplateUnchanged && !Template.IsEmpty() && Text == Template)
		{
			Warnings.Add(LOCTEXT("TemplateUnchanged", "The description is still the template."));
		}

		if (Settings->MinimumLength > 0)
		{
			FString Written = Text;
			if (!Template.IsEmpty())
			{
				Written.ReplaceInline(*Template, TEXT(""));
			}
			Written.TrimStartAndEndInline();
			if (Written.Len() < Settings->MinimumLength)
			{
				Warnings.Add(FText::Format(LOCTEXT("TooShort", "The description is short ({0} characters, at least {1} expected)."),
					FText::AsNumber(Written.Len()), FText::AsNumber(Settings->MinimumLength)));
			}
		}

		if (Settings->bRequireTaskId && !Settings->TaskIdPattern.IsEmpty())
		{
			const FRegexPattern Pattern(Settings->TaskIdPattern);
			FRegexMatcher Matcher(Pattern, Text);
			if (!Matcher.FindNext())
			{
				Warnings.Add(LOCTEXT("NoTaskId", "No task or bug id (e.g. PROJ-123 or #123)."));
			}
		}

		TArray<FChangeDescriptionGeneratorCategory> Categories = Settings->Categories;
		Categories.Append(GetDefault<UChangeDescriptionGeneratorSettings>()->PersonalCategories);
		for (const FString& Required : Settings->RequiredCategories)
		{
			const FChangeDescriptionGeneratorCategory* Category = Categories.FindByPredicate([&Required](const FChangeDescriptionGeneratorCategory& Candidate)
			{
				return Candidate.Name.Equals(Required, ESearchCase::IgnoreCase);
			});
			if (!Category || Category->Entries.Num() == 0)
			{
				continue;
			}
			const bool bFound = Category->Entries.ContainsByPredicate([&Text](const FString& Entry)
			{
				return !Entry.IsEmpty() && Text.Contains(Entry, ESearchCase::IgnoreCase);
			});
			if (!bFound)
			{
				Warnings.Add(FText::Format(LOCTEXT("MissingCategory", "No {0} (e.g. {1})."), FText::FromString(Category->Name), FText::FromString(Category->Entries[0])));
			}
		}
		return Warnings;
	}
}

#undef LOCTEXT_NAMESPACE
