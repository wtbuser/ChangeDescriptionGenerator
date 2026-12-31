# Change Description Generator

An Unreal Editor plugin that keeps files out of the **default changelist** and makes changelist descriptions faster to
write.

1. **Catches files placed in the default changelist.** When the editor marks a new asset for add, checks a file out,
   or marks one for delete, the file goes to the default changelist. The plugin notices and asks where it belongs:
   - **an existing changelist**, picked from the pending changelists (number and first line of the description),
   - **a new changelist**, written right there with the smart description buttons,
   - or **leave it in default**.

   Files that arrive together (a save of several assets, for example) are asked about together. Files that arrive while
   the window is open are added to it. **World Partition actors** (one file per actor) show their actor label next to their
   hashed file name, e.g. *58E3PLY8JFYHUCC81NRKQ2 (BP_Door_12)*, in the file list and in the *This Change* drop-down,
   and are grouped under their level with a checkbox for the whole level. An actor that isn't loaded shows its class
   instead; a deleted one shows *deleted actor*. Large groups start collapsed.

   The **most likely changelist is selected first**, with the reason shown under the picker: one that already has
   changes to the same level, then one with files from the same folder, then the one used last. Most of the time
   Ctrl+Enter is all it takes. Check **"Send new files to this changelist without asking"** and later files are
   moved there automatically for the rest of the session. A notification tells you each time, with a
   *Stop auto-sorting* link.
2. **Smart buttons below the description box.** Each one drops down a list, and clicking an entry inserts it at the
   cursor. **Shift+click** inserts the long form: the full package path, or the task's URL.

   | Button | Lists |
   | --- | --- |
   | **Auto** | No list: one click drafts the whole description. See *Auto* below. |
   | **This Change** | A one-line summary of the checked files (*"Updated SM_Rock, T_Rock_D. Added BP_Door. Arena: 12 actors edited, 2 added."*), the full file list, or any one file. |
   | **Tasks & Bugs** | Your **Jira issues** (when set up, see below), then tasks and bugs from your browser's **open tabs** and **recent history**: Jira, Azure DevOps, GitHub, GitLab, Linear, YouTrack, ShotGrid. You can add your own tracker. |
   | **AI Changes** | What AI tools did in this project: **Claude Code** and **Codex** sessions (what was asked, the code files edited, the assets touched through MCP tools), **notes agents left**, and **AI sessions you marked** for tools like ChatGPT. Sessions that touched the files being described come first. See *AI changes* below. |
   | **Recent Files** | Assets you saved recently. |
   | **Recent Assets** | Assets you opened in an asset editor recently. |
   | **Recent Levels** | The levels open now, then the levels you opened or saved recently. |
   | **Shipping Levels** | Levels listed in the project settings, plus the maps the project packages (*List of maps to include in a packaged build*) and the game default map. |
   | **Department** | Art, Animation, Audio, Design, Engineering, Level Design, Lighting, UI, VFX, QA, Build. Inserts `[Art] `. |
   | **Bug Status** | Fixed, Partial fix, WIP, Needs verification, Regression fix, Workaround, Cannot reproduce, Won't fix. |
   | **Change Type** | Feature, Bug fix, Polish, Optimization, Refactor, Cleanup... |
   | **Tags** | `#review`, `#rb none`, `#jira none`, `#preflight`... each on a new line. |
   | **Recent Descriptions** | Descriptions of the changelists you created recently. |

   Department, Bug Status, Change Type and Tags are **plain lists you edit**. You can rename them, delete them or add
   more. Each list has its own insert format, like `[{0}] ` or `{0}: `. Long drop-downs can be searched by typing.

## Auto

**Auto** drafts a description of what matters most in the changelist, for you to edit before saving:

```
[Level Design] PROJ-123 Arena: moved 12 actors, added BP_Door_12.
Added BP_Door (+1 mesh, 1 material, 2 textures). Updated SM_Rock.
AI-assisted (Claude Code): Add a door to Arena
```

It follows fixed rules, runs on your machine, and sends nothing anywhere:

- **The most important change goes on the first line.** Levels, Blueprints and code rank above meshes and materials,
  which rank above textures. Adds, moves and deletes rank above edits of the same kind.
- **Supporting assets are counted, not listed.** A texture used by a material used by a Blueprint of the same
  changelist is folded into the Blueprint. Large batches read as *"Updated 24 textures in Props/Rocks"*.
- **Moves are recognized**: an added asset plus a deleted one (or a redirector) with the same name.
- **What you did comes from the undo history** (*"moved 12 actors"*, *"BP_Door (add Variable)"*), so it only covers
  the current editor session. Undone edits don't count. Without history it just says *edited* or *updated*.
- **A department, a task or an AI session is only added when it's clear.** The path rules' prefix wins over a guessed
  department, and a department must be in the project's list. A task must share words with the changed files, more than
  any other task does. An AI session must have edited one of the files. Turn AI lines off with *Project Settings >
  Auto Include AI Sessions*.

It says what changed, rarely why: add that yourself. Your text is never replaced. The draft goes after it, and
clicking Auto again updates the draft unless you edited it. Tasks and AI sessions come from the same sources as their
own buttons, with the same permissions.

## Opening it again

The window opens by itself when files land in the default changelist, but every part of it can be reopened at any
time, for instance to add to a changelist you already made:

| Action | What it does | Shortcut |
| --- | --- | --- |
| **New Changelist...** | Write a new changelist, and move files from the default changelist into it. | Ctrl+Shift+Alt+N |
| **Sort Default Changelist...** | Move whatever is in the default changelist now to an existing or a new changelist. | Ctrl+Shift+Alt+D |
| **Edit Changelist Description...** | Reopen the description editor, smart buttons included, on the changelist you used last (its number is in the menu entry), or pick another. | Ctrl+Shift+Alt+E |
| **Gather Missing Dependencies...** | See *Missing dependencies*. | none |

They are in the **Changelists** button of the level editor toolbar, in *Tools > Change Description Generator*, and in
the source control menu of the status bar. *Edit Description*, *New Changelist* and *Gather Missing Dependencies* are
also in the right-click menu of the **View Changelists** window (which doesn't tell plugins which changelist was
clicked, so the window opens with a changelist picker). Shortcuts can be changed in *Editor Preferences > Keyboard
Shortcuts > Change Description Generator*. After the window moves files or saves a description, its notification also
has an **Edit Description...** link that reopens it on that changelist.

The Edit window has two modes:

- **Add to the description** (the default): the current description is shown above, read-only, and what you write
  (smart buttons included) is appended to it on a new line. Picking another changelist keeps what you wrote.
- **Replace the description**: the whole description is loaded in the box, and what is there when you save replaces it.

Switching to *Replace* loads the current description with your addition already at its end; switching back to *Add to*
keeps only the part after the current description. Description checks, when on, run on the description as it will
be once saved.

## Installing

1. Clone or copy this repository into your project's `Plugins/` folder, e.g.
   `git clone https://github.com/wtbuser/ChangeDescriptionGenerator Plugins/ChangeDescriptionGenerator`.
2. Regenerate project files and build, or let the editor compile it on startup.
3. Enable **Change Description Generator** under *Edit > Plugins* if it is not enabled already. It enables the engine's
   **SQLiteCore** plugin, which it uses to read browser history.

It is an editor-only module (`Type: Editor`, loaded at `PostEngineInit`), written against UE 5.1+ APIs. It needs a
source control provider that has changelists, such as **Perforce** or Unity Version Control. With Git or SVN, the
smart description buttons still work, but there's nothing to sort.

## Missing dependencies

Submitting can fail with *"... is referenced and must also be added to revision control"*: an asset in the changelist
references another asset that isn't submitted with it. The referenced asset was never marked for add, or it's
marked for add in another changelist (often the default one). **Gather Missing Dependencies** finds those assets and
pulls them in.

It opens from *Tools > Change Description Generator*, from the status bar's source control menu, and from the right-click
menu of the **View Changelists** window. Pick a changelist and it lists every project asset that changelist references
(directly, or through another missing asset) that wouldn't be submitted with it:

| Listed as | Checked | What *Add to Changelist* does |
| --- | --- | --- |
| *Not in source control* (the **?** in the Content Browser) | yes | Marks it for add, then moves it in |
| *Marked for add in changelist 1234* / *in the default changelist* | yes | Moves it in |
| *Checked out in changelist 1234* | no (optional: the depot has a version) | Moves it in |
| Soft references (with *Include Soft References*) | no | Moves it in, marking it for add first when needed |

Each row shows the file (actors with their label), which asset of the changelist references it, and where it is now,
so you can see what is being pulled in before anything changes. Engine and engine-plugin content is skipped.

**In the Which changelist? / New Changelist window**, under the file list, a preview shows what the checked files
reference that wouldn't be submitted with them (it runs when the window opens; *Check Again* after changing the
selection). Checked ones move along when you confirm: the button then reads e.g. *Create and Move (+2 needed)*.
**Gather Missing Dependencies...** next to it opens the full window, for any changelist.

It also runs on its own:

- **After the Change Description Generator window moves files** (or creates a changelist): if the changelist now
  references assets that wouldn't be submitted with it, the window opens with them listed. When files were moved
  automatically (auto-sort), a notification offers it instead. Turn this off with *Editor Preferences > Check
  Dependencies After Move*.
- **In the Submit dialog**: each missing asset gets a warning saying where it is, plus how to pull it in. The engine's
  own error only says it's missing. Turn this off with *Project Settings > Hint Dependencies On Submit*.

## How the default changelist is caught

The engine has no hook to choose a changelist *before* a file is marked for add or checked out: those operations always
target the default changelist. So the plugin catches the files right after they land:

1. It listens to the source control provider's *state changed* event, and waits `PromptDelay` (1 s) so a batch of saves
   is handled once.
2. It checks the source control cache for a pending file it has not seen yet. This check is cheap and makes no server
   call.
3. If it finds one, it refreshes the pending changelists (`FUpdatePendingChangelistsStatus`) and takes the files that
   are new in the default changelist.
4. It asks where they go, then moves them (`FMoveToChangelist`) or creates the changelist (`FNewChangelist`).

When the editor starts, everything already pending is recorded as known, so you are only asked about files that arrive
afterwards. A reverted file is forgotten, so it is caught again if it comes back. The window never opens on top of a
modal dialog (save, check out) or during Play In Editor. It waits until they close.

Files changed outside the editor (in P4V, say) are not caught. The editor does not hear about them.

## Jira

To list each user's Jira issues under **Tasks & Bugs**:

1. In *Project Settings > Plugins > Change Description Generator > Jira*, set **Jira Url**, e.g. `https://studio.atlassian.net`
   (Jira Cloud) or `https://jira.studio.com` (Jira Data Center / Server). Submit `DefaultEditor.ini`.
2. Each user enters their credentials in *Editor Preferences > Plugins > Change Description Generator > Jira*:

   | | Jira User | Jira Token |
   | --- | --- | --- |
   | Jira Cloud | your Atlassian account email | an [API token](https://id.atlassian.com/manage-profile/security/api-tokens) |
   | Jira Data Center, token | leave empty | a personal access token (*Profile > Personal Access Tokens*) |
   | Jira Data Center, password | your user name | your password |

Issues come from **Jira Query**, by default `assignee = currentUser() AND statusCategory != Done ORDER BY updated DESC`.
Users can override it with **Jira Query Override**. Each issue is listed as *PROJ-123 [In Progress] Summary*. Clicking
it inserts **Jira Insert Format** (`{id} ` by default; `{title}`, `{status}`, `{type}` and `{url}` also work).
Shift+click inserts the URL. Results are cached for a minute, and *Refresh Jira* in the drop-down runs the query
again. Jira Cloud uses REST API v3 (`/rest/api/3/search/jql`), Data Center uses v2 (`/rest/api/2/search`).

The token is saved in plain text in `Saved/Config/<Platform>/EditorPerProjectUserSettings.ini`. That file is per user
and never submitted, but it is readable by anyone with access to the machine.

## Tasks and bugs from the browser

Nothing is read until you allow it. The first time you open **Tasks & Bugs**, it asks *"Also look for tasks in your
browser tabs and history?"* with **Allow** and **Don't Allow**. The answer is saved, and you can change it later with
*Editor Preferences > Browser Access* (`Ask`, `Allowed`, `Off`).

To remove the feature for everyone on a project, untick *Project Settings > Plugins > Change Description Generator >
Allow Reading Browsers*. Browsers are then never read and nobody is asked; Jira issues still appear under
**Tasks & Bugs**.

Once allowed, the **Tasks & Bugs** button reads the browsers installed on this machine: Chrome, Edge, Brave, Vivaldi, Opera,
Chromium (every profile) and Firefox (every profile), on Windows, macOS and Linux.

- **Open tabs** come from Chromium's session files (`Sessions/Session_*`) and Firefox's
  `sessionstore-backups/recovery.jsonlz4`.
- **History** comes from Chromium's `History` and Firefox's `places.sqlite` databases. The plugin copies them to
  `Saved/ChangeDescriptionGenerator/` first, because the browser keeps them locked, and deletes the copies afterwards.

Only URLs matching a **tracker pattern** are kept. The plugin shows the task id and a cleaned-up page title
(*"PROJ-123  Crash when saving"*). Nothing is sent anywhere. The scan runs on a worker thread when the window opens,
and its results are cached for 30 seconds. **Scan Again** in the drop-down forces a new scan.

Tracker patterns live in *Project Settings > Plugins > Change Description Generator > Tracker Patterns*. Each one is a regular
expression whose first capture group is the id, plus an insert format:

| Tracker | URL pattern | Inserts |
| --- | --- | --- |
| Jira | `/browse/([A-Z][A-Z0-9_]+-[0-9]+)`, `[?&]selectedIssue=(...)` | `PROJ-123 ` |
| Azure DevOps | `/_workitems/edit/([0-9]+)` | `#1234 ` |
| GitHub | `github\.com/[^/]+/[^/]+/issues/([0-9]+)` | `#12 ` |
| GitLab | `/-/issues/([0-9]+)` | `#12 ` |
| Linear | `linear\.app/[^/]+/issue/([A-Z][A-Z0-9]+-[0-9]+)` | `ENG-42 ` |
| YouTrack | `youtrack[^/]*/(?:[^?#]*/)?issue/([A-Z][A-Z0-9_]+-[0-9]+)` | `PROJ-7 ` |
| ShotGrid | `(?:shotgrid\.autodesk\.com\|shotgunstudio\.com)/detail/(?:Task\|Ticket\|Bug)/([0-9]+)` | `Task 5678 ` |

The insert format can use `{id}`, `{title}`, `{url}` and `{tracker}`. For example, `{id}: {title}` gives
*"PROJ-123: Crash when saving"*. For a self-hosted tracker, add a pattern. For a browser profile in an unusual place,
add its history file under *Editor Preferences > Additional Browser History Files*.

## AI changes

The **AI Changes** button lists AI work on the project, so a description can say what was AI-assisted. Click an
entry to insert one line, e.g. *"AI-assisted (Claude Code): Add a door spawner to Arena"* (format: *Project Settings
> AI Insert Format*, with `{agent}`, `{title}`, `{files}`, `{assets}`, `{edits}`, `{time}`). Shift+click inserts a
detailed block:

```
AI-assisted (Claude Code, Nov 21 14:02-14:40): Add a door spawner to Arena
- Code: DoorSpawner.cpp, DoorSpawner.h
- Assets: BP_Door, Arena (actors)
- tools: spawn_actor x12, set_actor_property x3; editor: Spawn Actor x12; saved: Arena (actors), BP_Door
```

Sessions that touched files of the changelist come first, under *Touched these files*, with one entry that sums
them all up. The work comes from three places:

| Source | What is read | Covers |
| --- | --- | --- |
| **AI session logs** (asks first) | Claude Code's `~/.claude/projects/*/*.jsonl` (or `$CLAUDE_CONFIG_DIR`) and Codex CLI's `~/.codex/sessions/**/*.jsonl` (or `$CODEX_HOME`), last 3 days | Claude Code in the terminal, the Claude desktop app's Code tab and the IDE extensions; Codex CLI. Code edited with their edit tools, and assets touched through **MCP tools**, such as an Unreal MCP server. |
| **Notes agents leave** | `Saved/ChangeDescriptionGenerator/AINotes.jsonl` | Any agent that can run editor Python (most Unreal MCP servers can) or write a file. |
| **AI sessions you mark** | Editor edits, saves, and code / config files changed on disk between *Start AI Session* and *End AI Session* | Tools whose work can't be read: **ChatGPT**, claude.ai or Gemini in a browser, Copilot... |

A session log counts when the session ran in the project folder, edited a file in it, touched `/Game/...` assets,
or used a tool whose name contains `unreal`. Next to each session, the plugin also lists what happened in the
editor while it ran: the undoable edits (*Spawn Actor x12*) and the packages saved. Edits made through an Unreal
MCP server go through the same editor operations, so they show up even when the session log says little. That
editor list comes from memory, so it only covers what happened since the editor started.

Agents often edit code through shell commands instead of their edit tools, and those edits aren't in the session
log. So each session also lists the project's code and config files (`Source/`, `Config/`, `Plugins/`,
`Content/Python/`) whose timestamp changed while it ran, as *"Also changed on disk during the session"*. Those can
include your own edits made at the same time.

**Reading the session logs needs permission.** The first time you open *AI Changes*, it asks *"Read your Claude Code
and Codex session logs?"*. The answer is saved under *Editor Preferences > AI Access* (`Ask`, `Allowed`, `Off`). Only
the sessions about this project are listed, and nothing leaves the machine. Notes and marked sessions work without it.

**ChatGPT, claude.ai and other chat apps** keep conversations on their servers, so nothing can be read from them.
Mark the time instead: *Tools > Change Description Generator > Start AI Session > ChatGPT* (also in the *AI Changes*
drop-down), work, then *End AI Session*. Everything saved in the editor meanwhile, and the code and config files
changed under `Source/`, `Config/`, `Plugins/` and `Content/Python/`, are listed as that session's work.

**Agents can say what they did.** From editor Python, which most Unreal MCP servers can run:

```python
unreal.ChangeDescriptionGeneratorLibrary.add_ai_note(
    "Claude", "Added a door spawner to Arena", ["/Game/Maps/Arena", "Source/Game/DoorSpawner.cpp"])
```

The same function is callable from Blueprints (*Add AI Note*). An agent working outside the editor can append the
same JSON line to `Saved/ChangeDescriptionGenerator/AINotes.jsonl` itself:

```json
{"time": "2026-11-21T14:02:00Z", "agent": "Codex", "summary": "Added a door spawner", "files": ["Source/Game/DoorSpawner.cpp"]}
```

To make agents do it on their own, add a line like this to the project's `CLAUDE.md` or `AGENTS.md`:

> When you change files or assets in this Unreal project, call
> `unreal.ChangeDescriptionGeneratorLibrary.add_ai_note(agent, summary, files)` (or append a line to
> `Saved/ChangeDescriptionGenerator/AINotes.jsonl`) with a one-line summary and the files or packages you changed.

## Path rules (optional, off by default)

*Project Settings > Path Rules*. Each rule has path wildcards (`/Game/Audio/*`, `*.wav`, `*/Source/*`), a
**description prefix** (`[Audio] `) and a **changelist keyword** (`[Audio]`). When files match a rule:

- a pending changelist whose description contains the keyword is **selected first** ("matches the Audio path rule"),
- a new changelist's description **starts with the prefix**.

Rules only change what is selected or pre-filled when the window opens. They never move files, open windows or
add prompts. World Partition actors follow the rules of their level. The project comes with example rules (Audio,
Animation, UI, VFX, code, config) that do nothing until **Enable Path Rules** is turned on. A user who doesn't want
them can tick *Editor Preferences > Ignore Path Rules*.

## Description checks (optional, off by default)

*Project Settings > Description Checks > Check Descriptions*. When on, descriptions are checked for:

- a **task or bug id** (`Task Id Pattern`, matches `PROJ-123` and `#123` by default),
- an entry from each **required category**, e.g. `Department` (any of its entries, like `Art`, anywhere in the text),
- a **minimum length**, not counting the template (10 characters by default),
- a description that is still the **unchanged template**.

Problems show live, in orange, under the description box of the Change Description Generator window. With **Check On Submit**
(on by default once checks are enabled), they also appear as warnings in the editor's **Submit** dialog, through the
same pre-submit validation step that Data Validation and Level Diff use. Checks are **warnings only**: they never block
a submit. The default changelist is not checked at submit, since its description is written in the Submit dialog
itself. The submit check reads the changelist's saved description, so text typed in the Submit dialog itself is not
re-checked there.

## Settings

**Project Settings > Plugins > Change Description Generator** (saved to `DefaultEditor.ini`, shared with the team):

| Setting | Default | |
| --- | --- | --- |
| Description Template | empty | Text a new description starts with. |
| Categories | Department, Bug Status, Change Type, Tags | The editable drop-down buttons: name, entries, insert format (`{0}` is the entry, `\n` a new line). |
| Shipping Levels | empty | Levels listed under *Shipping Levels*. |
| Include Packaging Maps | on | Also list the packaged maps and the game default map. |
| Tracker Patterns | see above | How tasks and bugs are recognized in URLs. |
| Allow Reading Browsers | on | Off removes browser reading for everyone on the project (no one is asked). |
| Enable Path Rules / Path Rules | off / examples | See *Path rules*. |
| Hint Dependencies On Submit | on | In the Submit dialog, say where each missing referenced asset is and how to pull it in. |
| Check Descriptions, Check On Submit, Require Task Id, Task Id Pattern, Required Categories, Minimum Length, Warn If Template Unchanged | off, on, on, `PROJ-123` / `#123`, empty, 10, on | See *Description checks*. |
| Jira Url / Jira Query / Jira Insert Format / Jira Max Issues | empty / my open issues / `{id} ` / 30 | See *Jira*. |
| Auto Include AI Sessions | on | Let *Auto* add a line for the AI sessions that worked on the files. |
| AI Insert Format | `AI-assisted ({agent}): {title} ` | What *AI Changes* inserts. See *AI changes*. |

**Editor Preferences > Plugins > Change Description Generator** (per user):

| Setting | Default | |
| --- | --- | --- |
| Prompt For Default Changelist | on | Ask when files land in the default changelist. |
| Prompt Style | Window | `Window` opens the window right away. `Notification` shows a toast with *Choose Changelist...* / *Leave in Default* first. |
| Catch Added / Checked Out / Deleted Files | on / on / on | Which kinds of files to ask about. |
| Ignored Files | empty | Wildcards matched against the full path and the package name, e.g. `*.ini`, `/Game/Developers/*`. |
| Prompt Delay | 1 s | How long to wait after the last source control change. |
| Wait For Play In Editor To End | on | Don't interrupt PIE. |
| Personal Categories | empty | Your own extra drop-down buttons. |
| Max Recent Items | 25 | How many recent files, assets, levels and descriptions are kept. |
| Ignore Path Rules | off | Ignore the project's path rules. |
| Check Dependencies After Move | on | After files are moved, list the assets they reference that wouldn't be submitted with them. |
| Include Soft References | off | Also list softly referenced assets when gathering dependencies (unchecked). |
| Browser Access | Ask | `Ask` the first time, `Allowed` or `Off`. Has no effect when the project turns *Allow Reading Browsers* off. |
| Browser History Days | 7 | How far back the history goes. |
| Max Browser Tasks | 40 | How many tasks are listed. |
| Additional Browser History Files | empty | Extra Chromium `History` or Firefox `places.sqlite` files. |
| Jira User / Jira Token / Jira Query Override | empty | Your Jira credentials, and your own query. |
| AI Access | Ask | Read Claude Code and Codex session logs: `Ask` the first time, `Allowed` or `Off`. |
| Read Claude Code / Read Codex | on / on | Which session logs to read. |
| AI History Days | 3 | How far back AI sessions and notes are listed. |
| Claude Config Directory / Codex Home Directory | empty | Where the logs are, when not `~/.claude` / `~/.codex`. |

Recent files, assets, levels and descriptions are kept in `EditorPerProjectUserSettings.ini`, so they survive editor
restarts.

## Code layout

| File | Role |
| --- | --- |
| `ChangelistWatcher` | Notices files arriving in the default changelist, routes them (window, notification or auto-sort). |
| `ChangelistOperations` | Wrappers for the source control changelist operations (list, refresh, create, move, edit), and World Partition actor names. |
| `ChangelistAutoDescription` | The rules behind the *Auto* button. |
| `ChangelistDependencies` | Finds the assets a changelist references that wouldn't be submitted with it, and pulls them in. |
| `SChangelistDependencies` | The Missing Dependencies window. |
| `ChangelistRules` | Path rules, the likely-changelist guess, and the description checks. |
| `ChangelistSubmitCheck` | Adds the description checks to the Submit dialog's validation. |
| `JiraTaskSource` | Queries Jira for the user's issues. |
| `AIActivity` | Reads Claude Code and Codex session logs, keeps the editor's recent edits and saves, manual AI sessions and agent notes. |
| `ChangeDescriptionGeneratorLibrary` | `AddAINote`, callable from Python and Blueprints. |
| `SChangelistPrompt` | The window: file tree grouped by level, existing / new / leave choice, auto-sort checkbox; also the New and Edit Description windows. |
| `SChangelistDescriptionEditor` | The description box and its smart buttons. Reusable on its own. |
| `ChangelistSuggestions` | Records recent saves, opened assets and levels, and turns everything into suggestions. |
| `BrowserTaskScanner` | Reads browser sessions and history on a worker thread and matches the tracker patterns. |
| `ChangeDescriptionGeneratorSettings` | Project and user settings. |

## Tests

`Automation RunTests ChangeDescriptionGenerator` in the editor console, or *Tools > Test Automation*.
