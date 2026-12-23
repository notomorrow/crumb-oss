# Desktop client

> `crumbui`, the wxWidgets desktop program for managing servers, depots and workspaces.
>
> **Build step:** [Alongside: Desktop client](Plan.md#alongside-desktop-client)
>
> **Related:** [Commands](Commands.md), [Workspace](Workspace.md), [Code and build](Code.md)

`crumbui` is a desktop front end over `Crumb.Client`. It does what `crumb` does, for people who would rather not type it, and adds the overview a command line can't give: every workspace on the machine, what is opened in each, and the stream's history beside it.

## Rules

1. **A front end, not a second client.** Every action calls one `Crumb.Client` operation, the same one the matching applet calls. The GUI never builds a wire message. When it needs something the client library lacks, such as listing a server's workspaces, the operation is added to `Crumb.Client` first, with its test against a real server.
2. **The window never waits on the network.** Client operations run on a worker thread. The UI thread only draws and posts jobs.
3. **Shows only what exists.** A command appears in the GUI once its client operation exists. Checkout, locks, shelves and merges arrive with their build steps, and until then there is no disabled placeholder for them.
4. **Says what the command line says.** Each operation writes its result to the log pane in the applet's line shape, `<state> <path> <detail>`, so a person can move between the two and read the same thing.
5. **Native widgets only.** Stock wxWidgets controls, system colours and fonts, so it follows light and dark mode. No custom drawing and no bundled icon set beyond `wxArtProvider`.

## Layout

```
+--------------------------------------------------------------------------+
| [Sync] [Add] [Revert] [Submit]  |  [Refresh]                     toolbar |
+----------------+---------------------------------------------------------+
| Servers        |  Files | Pending | History                              |
|  localhost:2786|                                                         |
|   Workspaces   |   the page for the sidebar's selection                  |
|    ethan-main  |                                                         |
|    ethan-dev   |                                                         |
|  build:2786    |                                                         |
|                +---------------------------------------------------------+
|                |  log pane: one line per file, as crumb prints it        |
+----------------+---------------------------------------------------------+
| user@server  ·  workspace  ·  stream  ·  have @1204        status bar    |
+--------------------------------------------------------------------------+
```

- **Sidebar.** A tree of servers, each with the workspaces on this machine that belong to it. Servers come from the stored credentials. Workspaces come from the GUI's own list of local roots.
- **Main area.** A server page when a server is selected, a workspace notebook when a workspace is.
- **Log pane.** Every operation's output and errors, newest at the bottom. Errors are also shown in a message box only when they stopped something the user asked for.
- **Status bar.** The user and server, the workspace and its stream, the have list's base change, and what the worker is doing now.

## Server page

| Part | Shows | Actions |
| --- | --- | --- |
| Info | Server id, protocol version, the logged in user | Log out |
| Depots | Depots and their streams | Create depot (admin) |
| Workspaces | Every workspace of the user on the server: name, stream, host, root | New workspace, Delete workspace, Open if its root is on this machine |
| Users | | Create user (admin), showing the new token once in a box it can be copied from |

Admin actions are always offered and the server refuses them for a user who isn't one. The refusal goes to the log pane and a message box.

## Workspace notebook

| Page | Shows | Actions |
| --- | --- | --- |
| Files | The result of `GetStatus`: a tree of the workspace's folders with each file's state (Opened with its action, Hijacked, Missing, Untracked). Unchanged files are hidden unless "Show all" is ticked. | Add (untracked files or folders), Revert (opened files), Sync selection, Reveal in file manager |
| Pending | The default pending change: its opened files with action and type, and a description box | Submit, Revert |
| History | `GetLog` for the stream, newest first: change, user, date, first line of description. Selecting a change runs `DescribeChange` and lists its files below. | Sync to this change, Open a revision (`PrintFile` to a temporary file, shown in a read-only text window for Text types, and by size and content id otherwise) |

Status is refreshed after every operation that changes the workspace, on Refresh, and when the window regains focus if the last refresh is older than a few seconds. It is never polled on a timer.

## Dialogs

- **Connect.** Server as `host:port` and a token. Runs `Login`, which stores the token, and adds the server to the sidebar.
- **New workspace.** Name, stream (picked from the server's streams), root folder, line endings. Runs `CreateWorkspace` and adds the root to the GUI's list.
- **Open workspace.** A folder picker. Uses `Workspace::Find`, so any folder inside a workspace will do.
- **Sync.** Head or a change number, Force, and a Preview button that runs the sync with `bPreview` and lists what it would do before the user commits to it. Blocked files are listed with their reason.
- **Submit.** The files to be published and the description. Progress follows `SubmitOptions::OnStage`: chunking, uploading with a byte count, committing.
- **Delete workspace** and anything else that can't be undone asks once, naming what will be lost.

## Structure

`Crumb.Gui` is a module beside `Crumb.Cli`. It depends on `Crumb.Client` and, privately, on wxWidgets. Nothing else in Crumb includes a wx header.

| Part | Folder | Holds |
| --- | --- | --- |
| Session | `Gui/Session/` | `ClientWorker`, one thread with a queue of jobs. Each open workspace and each server page has a `ClientSession` that owns its `Workspace` and `Connection` and is only touched on the worker. No wx types beyond the event hand-off. |
| Model | `Gui/Model/` | Plain data the views draw, built on the worker from client results: `FileTreeModel`, `ChangeListModel`, `GuiSettings`, and the functions that format log pane lines. No wx headers, so it is tested like any other module. |
| Views | `Gui/Views/` | `MainFrame`, `Sidebar`, `ServerPage`, `WorkspacePage` with its three pages, `LogPane`. |
| Dialogs | `Gui/Dialogs/` | One class per dialog above. |
| App | `Gui/GuiApp` and `Source/Launch/CrumbGuiMain.cpp` | The `wxApp`. It does what `LaunchApplet` does before any window opens: sets the main thread id, registers log channels and starts a `TaskSystem`. |

### Threading

- A job is a `Function<void()>` posted to `ClientWorker`. It runs a client operation, builds a model from the result, and hands the model back with `CallAfter` on the view that asked. The UI thread never touches a `Connection`, a `Workspace` or the have list.
- Jobs for one session run in order, one at a time, which is what a `Connection` requires.
- A view that is destroyed while its job runs is not called back. Each view holds a liveness token the hand-off checks.
- A long job (sync, submit) reports progress the same way and can be cancelled between files. Cancelling never interrupts a step that Workspace.md says must finish, and the next run of the same command finishes the job as it does after any interruption.
- The connection is opened on first use and reopened once after a failure on this side. A second failure is reported and the session shows as disconnected.

### Style where wx meets Crumb

- Crumb's style holds inside `Crumb.Gui`: `String` not `wxString` or `std::string` outside the call into wx, `Result` for anything that can fail, no exceptions, `Function` not `std::function`.
- Conversion happens at the boundary, in two helpers, `ToWx(StringView)` and `FromWx(const wxString&)`, both UTF-8.
- Events are bound with `Bind` in the constructor. No event table macros.
- Windows are laid out with sizers, never fixed positions or sizes, apart from a default frame size.

## Settings

`Gui.cdf` sits beside `Credentials.txt`, in the folder `CRUMB_CONFIG_FOLDER` names or the user's config folder. It holds the list of workspace roots, the last selection, and the frame's size and splitter positions. It is replaced in one step. A root that no longer holds a workspace is shown greyed with a Remove action, not dropped silently.

Tokens are never written to `Gui.cdf`. They stay in `Credentials.txt`.

## Build

- wxWidgets 3.2 or later, found with `find_package(wxWidgets)`, so a system install (Homebrew, a distribution package) or vcpkg both work. In `vcpkg.json` it is the optional feature `gui`, so a server-only build doesn't pay for it.
- `CR_BUILD_GUI` is `AUTO` by default: the module and `crumbui` are built when wxWidgets is found and skipped with one status line when it isn't. `ON` makes a missing wxWidgets an error.
- `crumbui` is an app bundle on macOS and a windowed program on Windows.

## Testing

- `Gui/Model` and `Gui/Session` are tested with doctest against a real server on loopback, as the client is: a job posted to a `ClientWorker` produces the expected model.
- Views and dialogs are not unit tested. The exit test in [Plan](Plan.md#alongside-desktop-client) is run by hand.
