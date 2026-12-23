# Commands

> The `crumb` and `crumbd` command lines.
>
> **Build step:** All
>
> **Related:** [Workspace](Workspace.md), [Shelving](Shelving.md), [Merging](Merging.md), [Pancakes](Pancakes.md), [Code and build](Code.md)

Every command is an applet, and its arguments are `Arg` globals, with one syntax: `-Name value`, `-Name=value`, `-Name` alone for a bool, names ignoring case, and words without a dash as positional arguments. `crumb <command> -help` prints a command's arguments from their declarations.

```cpp
Arg<String> gArgSubmitChange("Submit.Change", "default", "Pending change to submit");
Arg<String> gArgSubmitDescription("Submit.Description", "", "Description of the change");
```

## crumb

| Command | Does |
| --- | --- |
| `login`, `logout` | Gets or drops a token for a server. |
| `workspace create <name> -Stream <path> [-Root <folder>]` | Registers a workspace and writes `.crumb/`. Also `workspace list`, `workspace delete`, `workspace view` to edit the view. |
| `sync [paths][@change] [-Force] [-AllowMassDelete] [-Preview]` | Brings the workspace to a change. Stops before deleting a quarter or more of the workspace unless told `-AllowMassDelete`. |
| `checkout <files> [-Change p31] [-Sync]` | Opens files for edit and makes them writable. `edit` is the same command. |
| `add <files> [-Type <type>]` | Opens new files for add. |
| `delete <files>` | Opens files for delete and removes them locally. |
| `move <from> <to> [-Keep]` | Opens a file for move. Works on folders with `...`. `-Keep` records a move already made on disk and touches no file but to make the target writable. |
| `revert <files> [-Unchanged]` | Closes opened files and restores them. `-Unchanged` reverts only files equal to their base. |
| `status [paths] [-Verify]` | Shows opened, needs resolve, hijacked, missing and untracked files, pairing a missing file with the untracked file it was moved to. |
| `reconcile [paths] [-Preview]` | Opens what changed outside Crumb, with a file moved unchanged opened as a move. |
| `diff [files][@rev] [-Against <rev>]` | Unified diff of text, and sizes and ids for binary. |
| `change new -Description "..."` | Makes a pending change. Also `change list`, `change edit`, `change delete`, and `change move <files> -To p31`. |
| `submit [-Change p31] -Description "..." [-Shelf p31]` | Publishes a pending change, or a shelf. |
| `shelve [-Change p31] [files] [-Revert] [-Delete]` | Stores, replaces or deletes a shelf. |
| `unshelve <p31> [files] [-Into p40] [-Force]` | Opens a shelf's files in this workspace. |
| `shelves [-User <name>] [-Stream <path>]` | Lists shelves. |
| `lock <files>`, `unlock <files> [-Force]` | Takes or releases a lock. |
| `stream create <path> -From <path>[@change]` | Branches a stream. Also `stream list`, `stream close`, and `stream switch <path>` to rebind the workspace. |
| `merge -From <stream>[@change] [-Change <n>] [-Preview]` | Opens a merge in a pending change. |
| `resolve [files] [-Auto] [-Theirs] [-Yours] [-Markers] [-Tool]` | Settles files that need resolve. |
| `log [paths] [-Max <n>]` | Changes that touched the paths, newest first. |
| `describe <change or p31>` | A change's description and files. |
| `filelog <file>` | One file's revisions, following moves and integrations. |
| `opened [-All] [paths]` | Who has what opened and locked. `-All` covers every workspace. |
| `print <file>[@rev] [-Out <path>]` | Writes a revision's content to standard output or a file. |
| `verify [paths]` | Rehashes workspace files against the have list. |
| `pancake create <stack> -Stream <path>` | Makes a stack of releases for a stream. Also `pancake stacks` to list them. |
| `pancake publish <stack>@<version> [-Change <n>] [-Notes "..."] [-NotesFile <file>]` | Tags a change as a release, the server's newest change unless one is given. |
| `pancake list <stack> [-Max <n>] [-All]` | A stack's pancakes, newest first. `-All` includes withdrawn ones. Also `pancake show <stack>[@<version>]`. |
| `pancake withdraw <stack>@<version> [-Undo]` | Stops offering a pancake, or offers it again. |
| `pancake check <stack> -Have <version>`, `pancake check -In <folder>` | Says whether the top of the stack differs from a version or from what a folder holds. |
| `pancake build <stack>[@<version>] [-Work <folder>] [-Rebuild] [-Wait <s>]` | Fetches a pancake's sources and builds them. |
| `pancake install <stack>[@<version>] -In <folder> [-Wait <s>] [-Start]` | Builds a pancake and installs it in a folder. |
| `pancake update -In <folder> [-Wait <s>] [-Start]` | Brings an installed folder to the top of its stack. |

## crumbd

| Command | Does |
| --- | --- |
| `init -Root <folder>` | Creates a server root with empty databases and an admin user. |
| `serve -Root <folder> [-Port 2786]` | Runs the server. |
| `depot create <name>` | Creates a depot and its `Main` stream. |
| `user create <name>`, `user disable <name>`, `user token <name>` | Manages users. |
| `permissions`, `typemap` | Prints or replaces the table from a CDF file. |
| `verify` | Rehashes every chunk and checks every content is whole. |
| `gc [-Preview]` | Removes chunks nothing names. |
| `backup -To <folder>` | Copies the databases, then the chunks. |
| `obliterate <path> [-Preview]` | Removes a path's history and content for good. Admin only, and asks again. |
| `report` | Sizes by stream and type, old shelves, long-held locks. |

## Output

- A command prints one line per file in a fixed shape, `<state> <path> <detail>`, which is stable for scripts.
- `-Json` on any reading command prints one JSON object per line instead, written with `JSON`.
- A command exits with 0 on success and 1 on failure, with the error on standard error. A failure never leaves a half-applied local state: local changes are made only after the server has answered.
