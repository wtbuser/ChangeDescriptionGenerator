#pragma once

#include "CoreMinimal.h"
#include "ChangeDescriptionGeneratorTypes.h"
#include "Widgets/SCompoundWidget.h"

class FMenuBuilder;
class SMultiLineEditableTextBox;
class SWrapBox;

/**
 * A changelist description box with a row of smart buttons below it. Each button drops down a list (recent files,
 * recent assets, recent levels, shipping levels, tasks and bugs from the browser, departments, bug status...) and
 * clicking an entry inserts it at the cursor. Shift+click inserts the long form (full path, URL).
 */
class SChangelistDescriptionEditor : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal(TArray<FChangelistFile>, FGetFiles);

	SLATE_BEGIN_ARGS(SChangelistDescriptionEditor) {}
		SLATE_ARGUMENT(FString, InitialText)
		/** The files of the changelist being described, for the "This Change" button. */
		SLATE_EVENT(FGetFiles, OnGetFiles)
		SLATE_EVENT(FSimpleDelegate, OnTextChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	FString GetDescription() const;
	void SetDescription(const FString& Description);
	/** Text that goes before what is written here (adding to an existing description): checks run on both together. */
	void SetCheckPrefix(const FString& Prefix);
	/** The description check warnings for the current text. */
	const TArray<FText>& GetWarnings() const { return Warnings; }
	void FocusTextBox();

private:
	/** Drafts a description from the files, tasks and AI sessions, and adds it to what is written. */
	FReply HandleAutoClicked();

	using FGetSuggestions = TFunction<TArray<FChangelistSuggestion>()>;
	using FAddEntries = TFunction<void(FMenuBuilder&)>;

	void AddButton(const FText& Label, const FText& Tooltip, FName Icon, const FText& EmptyText, FGetSuggestions GetSuggestions,
		TFunction<void()> OnOpening = nullptr, FAddEntries AddExtraEntries = nullptr);
	TSharedRef<SWidget> BuildMenu(int32 ButtonIndex);
	void InsertSuggestion(FChangelistSuggestion Suggestion);

	struct FButton
	{
		FGetSuggestions GetSuggestions;
		TFunction<void()> OnOpening;
		FAddEntries AddExtraEntries;
		FText EmptyText;
	};

	TSharedPtr<SMultiLineEditableTextBox> TextBox;
	TSharedPtr<SWrapBox> Buttons;
	TArray<FButton> ButtonInfos;
	TArray<FText> Warnings;
	FString CheckPrefix;
	/** The last draft the Auto button wrote, replaced by the next one unless it was edited. */
	FString LastAutoDraft;
	/** Why Auto wrote nothing, or what it couldn't use yet. */
	FText AutoStatus;
	void UpdateWarnings();
	FGetFiles OnGetFiles;
	FSimpleDelegate OnTextChanged;
};
