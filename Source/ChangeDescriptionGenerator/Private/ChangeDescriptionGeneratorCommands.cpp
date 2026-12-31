#include "ChangeDescriptionGeneratorCommands.h"

#define LOCTEXT_NAMESPACE "ChangeDescriptionGeneratorCommands"

void FChangeDescriptionGeneratorCommands::RegisterCommands()
{
	UI_COMMAND(EditDescription, "Edit Changelist Description...",
		"Reopen the description editor, smart buttons included, on the changelist you used last: add to its description, or replace it.",
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift | EModifierKey::Alt, EKeys::E));
	UI_COMMAND(NewChangelist, "New Changelist...",
		"Write a new changelist with the smart description buttons, and move files from the default changelist into it.",
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift | EModifierKey::Alt, EKeys::N));
	UI_COMMAND(SortDefault, "Sort Default Changelist...",
		"Move the files of the default changelist to an existing or a new changelist.",
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift | EModifierKey::Alt, EKeys::D));
	UI_COMMAND(GatherDependencies, "Gather Missing Dependencies...",
		"List the assets a changelist references that wouldn't be submitted with it (not in source control, or in another changelist), and pull them in.",
		EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE
