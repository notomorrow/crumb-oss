# Workspace

> The client's folder and its state, read-only files, checkout, exclusive locks, sync, reconcile and the submit sequence.
>
> **Build step:** [3 Depot and first submit](Plan.md#3-depot-and-first-submit) · [4 Checkout discipline](Plan.md#4-checkout-discipline)
>
> **Related:** [Depot](Depot.md), [Storage](Storage.md), [Shelving](Shelving.md), [Merging](Merging.md), [Commands](Commands.md)

## The folder

A workspace is a folder with a `.crumb/` folder at its root. Commands find it by walking up from the current folder.

```
MyWorkspace/
	.crumb/
		Workspace.cdf    server, workspace name, stream, view, settings
		State.db         the have list and a copy of what is opened
		Cache/           recently used chunks
		Tmp/             files being assembled
	.crumbignore         patterns never added or reported, committed like any file.
	                     A line with no slash matches a name in any folder, one with
	                     a slash is anchored at the root, and ! un-ignores
	Source/ Content/ ...
```

```
Workspace {
	Server = "crumb.example.net:2786"
	Name = "ethan-mac-main"
	Stream = "//Game/Main"
	View = [
		"..."
		"-Content/Cinematics/..."
	]
	LineEndings = "Native"
}
```

The workspace is also a row on the server, with its owner, host and stream, because opened files and locks belong to it. The view is the set of stream paths the workspace wants, as include patterns and `-` exclude patterns, later lines winning. A programmer can leave out raw art, and an artist can leave out `Source/`.

## What lives where

- **On the server.** Opened files, pending changes, locks and shelves. Other people need to see them, and they must survive a lost laptop.
- **In the workspace.** The have list. Only this workspace needs it, and keeping it local means `status` works with no server and the server holds no row per file per workspace.
- **Copied locally.** `State.db` keeps a copy of the workspace's opened files, refreshed by every command that talks to the server, so `status` can still tell an opened file from a hijacked one offline.

The have list is one base change for the whole workspace plus a row per file: path, the change it is at, content id, size, write time and type. Size and write time are the file's values on disk, which for a text file with CRLF endings differ from the stored size. The base change is what `sync` last brought the whole view to, so the next sync asks the server only for what changed between two changes instead of listing the stream.

## Read-only files

Sync writes every file read-only, with the write bits cleared on POSIX and the read-only attribute set on Windows. Checkout gives the owner's write bit back and no other. Files with the `Writable` flag are the exception.

An editor that refuses to save a read-only file is the feature. It is the moment a person finds out that someone else holds the lock, before the work is done and not after.

## Checkout

`crumb checkout <files>` asks the server to open each file for edit in a pending change.

1. The server checks that the file exists at the workspace's have revision and that the user may write it.
2. For an `Exclusive` file it takes the lock, as below.
3. It records the file in `Opened` with action Edit and its base change, the revision the workspace has.
4. The client makes the file writable.

`add`, `delete` and `move` open files the same way with their own actions. `revert` restores the file's have revision, clears the write bits and removes it from `Opened`, releasing any lock.

A file that isn't `Exclusive` can be checked out by many workspaces at once. The first to submit wins, and the others must sync and resolve before they can submit, as under [Sync](#sync).

## Exclusive locks

An `Exclusive` file can be opened by one workspace at a time in its stream.

- **Checkout takes the lock.** If another workspace holds it, checkout fails and says who and since when.
- **Head only.** Checkout of an exclusive file fails unless the workspace has the head revision, since work on a stale copy of an unmergeable file can only be thrown away. `checkout -Sync` syncs the file first.
- **Released on submit or revert.** An admin, or the owner from another workspace, can break a lock with `crumb unlock -Force`, which reverts the file on the server and leaves the other workspace's copy as a hijacked file if its content was changed.
- **Per stream.** The lock covers the file in one stream. Two streams can change the same binary file, and the merge then has to pick one, as [Merging](Merging.md#binary-files) says.

`crumb lock` takes the same lock on a non-exclusive file for someone who wants it for one change.

## Sync

`crumb sync [paths][@change]` brings the workspace to a change, the stream's latest by default.

1. The client sends its stream, view, base change and target change. The server streams back the files that differ between the two, with action, content id, size and type. Files whose have row differs from the base are checked one by one.
2. For each file the client decides: fetch, delete, or leave alone because its content id already matches.
3. Contents are fetched by chunk as [Storage](Storage.md#transfer) says, assembled in `Tmp/`, renamed into place, made read-only and given the have row.

A file that is opened is never overwritten. If the target revision is newer than its base, the local file is left as it is, its have row moves to the target, the client tells the server, and the file is marked as needing resolve on both sides. `crumb resolve` then merges with the old base as the base, the new head as theirs and the local file as yours, and moves the base forward. A file that isn't opened but was changed locally is a hijacked file, and sync stops on it unless told `-Force`.

Sync also stops, before it changes anything, when it would delete at least 20 files and at least a quarter of the files the workspace has, unless told `-AllowMassDelete`. A stream emptied by mistake looks the same to sync as a server that no longer lets the user read the files: the files are absent from the listing, so they look deleted. Asking first keeps a permission mistake on the server from emptying every workspace that syncs.

Each file's rename is atomic, so an interrupted sync leaves every file either old or new, and running sync again finishes the job.

## Status and reconcile

`crumb status` compares the workspace with the have list and the opened list. It trusts size and write time, and hashes only when those differ, or everything with `-Verify`. It also hashes the few untracked files that may be missing files moved, as under [Moved files](#moved-files).

A folder whose every file `.crumbignore` ignores, such as a build folder, is not read at all, so its size costs a status nothing. It is still read when the workspace has or has opened a file in it, since those are never ignored, or when a later `!` line might bring something in it back.

| State | Meaning |
| --- | --- |
| Opened | In a pending change. Shown with its action and whether it differs from its base. |
| Needs resolve | Opened, and its base is behind what was synced or merged. |
| Hijacked | Not opened, but its content differs from the have revision. |
| Missing | In the have list but not on disk. Names the untracked file it was moved to, when status pairs them. |
| Untracked | On disk, not in the have list and not ignored. Names the missing file it was moved from, when status pairs them. |

`crumb reconcile` turns what status finds into opened files: hijacked files are checked out, missing files are opened for delete, untracked files are opened for add, and a missing file and an untracked file that status paired are opened as a move. This is the answer to working offline. With no server, make the file writable by hand, keep working, and reconcile when the server is back. An exclusive file can then lose the race for its lock, which is the price of skipping the checkout.

### Moved files

A file moved outside Crumb, in a file browser or an editor's asset browser, shows as one missing file and one untracked file. Opened as a delete and an add, the new path would start a fresh history that `filelog` can't follow. So status pairs the two, and reconcile opens the pair as a move, with MoveDelete on the old path and MoveAdd on the new one. Reconcile opens what status paired, so the two can't disagree, and a desktop client built on status shows the same pairs.

- **Still missing and untracked.** A paired file keeps its state, since nothing is opened until reconcile. The missing file names its target and the untracked file names its source, and `status` prints them as `missing <old> moved to <new>` and `untracked <new> moved from <old>`.
- **Exact content.** An untracked file whose size on disk equals a missing file's have row is hashed in the missing file's stored form, so a text file with CRLF endings still matches, and the two pair when that hash equals the have row's content id. Only those untracked files are hashed, and only when some file is missing, so a status with nothing missing hashes nothing extra. Like a hijacked file, a pair is hashed again by each status until it is reconciled. A file moved and edited stays a delete and an add.
- **Ties broken by name.** When content alone gives a missing file more than one untracked candidate, or an untracked file more than one missing one, a pair is still made where exactly one candidate on each side has the same file name, as when a folder holding identical placeholder files is moved whole. The rest stay deletes and adds.
- **Empty files never pair**, since every empty file has the same content as every other.
- **Within the paths given.** Status pairs only files the paths cover, so reconciling the new folder alone opens an add.

`crumb move -Keep` records a move already made on disk. It opens the move on the server, makes the target writable if it is there, and leaves both paths on disk as they are. It is the way to keep the history of a file status can't pair, such as one moved and edited, and refuses a source already opened for delete as move always does, so revert the delete and the add first.

## Submit

`crumb submit [-Change p31] -Description "..."` publishes a pending change.

1. **Check locally.** Every opened file is hashed and chunked. An Edit whose content equals its base is dropped from the change unless `-KeepUnchanged`.
2. **Begin.** The client picks a submit key, saves it in the workspace, and sends it with the pending change id and, per file, its action, base change, type, content id and chunk list. The server checks that each file is opened by this workspace, that each base is still the head, that no file needs resolve and that the user may write each path. It stores the plan under the key and answers with the chunk hashes it lacks.
3. **Upload.** The client uploads the missing chunks. No lock is held and nothing is visible yet. If the upload dies, running submit again resumes it.
4. **Commit.** The server first rehashes every multi-chunk content in the plan from its stored chunks, so a chunk list can't claim a content id it doesn't add up to. Then in one transaction it checks the heads again, takes the next change number, writes the `Changes` row, the revisions and any integrations, updates each file's head, and removes the opened rows, the locks and the pending change. Then it answers with the number.
5. **Finish.** The client makes the files read-only and moves their have rows to the new change.

If a head moved between Begin and Commit, the commit fails as out of date and names the files. Nothing was published, and the uploaded chunks stay staged for the retry. A submit of 50 GiB therefore holds the server's write lock no longer than a submit of one line.
