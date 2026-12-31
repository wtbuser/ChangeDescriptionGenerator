#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"
#include "Styling/AppStyle.h"

/**
 * Keyboard shortcuts, rebindable in Editor Preferences > Keyboard Shortcuts > Change Description Generator. They work
 * anywhere in the level editor, and show next to the menu entries.
 */
class FChangeDescriptionGeneratorCommands : public TCommands<FChangeDescriptionGeneratorCommands>
{
public:
	FChangeDescriptionGeneratorCommands()
		: TCommands<FChangeDescriptionGeneratorCommands>(
			TEXT("ChangeDescriptionGenerator"),
			NSLOCTEXT("Contexts", "ChangeDescriptionGenerator", "Change Description Generator"),
			NAME_None,
			FAppStyle::GetAppStyleSetName())
	{
	}

	virtual void RegisterCommands() override;

	/** Reopens the description editor on the changelist used last (Ctrl+Shift+Alt+E). */
	TSharedPtr<FUICommandInfo> EditDescription;
	/** New changelist (Ctrl+Shift+Alt+N). */
	TSharedPtr<FUICommandInfo> NewChangelist;
	/** Sort the default changelist (Ctrl+Shift+Alt+D). */
	TSharedPtr<FUICommandInfo> SortDefault;
	/** Gather missing dependencies (no default shortcut). */
	TSharedPtr<FUICommandInfo> GatherDependencies;
};
