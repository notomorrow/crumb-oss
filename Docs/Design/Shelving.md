# Shelving

> Storing a pending change's files on the server without submitting, and unshelving them anywhere.
>
> **Build step:** [5 Shelving](Plan.md#5-shelving)
>
> **Related:** [Workspace](Workspace.md), [Storage](Storage.md), [Merging](Merging.md)

A shelf is a copy of a pending change's opened files kept on the server. It is not part of any stream's history and has no change number. It is how work is set aside, moved to another machine, handed to someone else, or shown for review before it is submitted.

## The model

- **One shelf per pending change.** A shelf belongs to a pending change and is named by it, `p31`. Shelving again replaces the files named, so the shelf follows the work.
- **What a shelved file holds.** Its stream path, action, base change, type and content id, and the source path for a move. That is everything `Opened` holds plus the content, so a shelf can be turned back into opened files exactly.
- **Stored like a submit.** The client hashes, chunks and uploads only the chunks the server lacks. A shelf of a 5 GiB map that differs from head by a few chunks costs a few chunks.
- **Visible to all.** Anyone who may read a path can list, diff and unshelve its shelved copy. `File@p31` names it in `diff` and `print`.
- **A root for collection.** Shelved content stays until the shelf is deleted. Submitting the pending change deletes its shelf.

## Shelve

`crumb shelve [-Change p31] [files]` stores the pending change's files, or only the ones named.

- The local files and the opened state are left as they are, so work continues.
- `-Revert` reverts the files locally after they are stored. This is the stash: the workspace is clean, and the work is on the server.
- Files opened in the `default` pending change are first moved to a new numbered one, since a shelf needs a name.

## Unshelve

`crumb unshelve p31 [-Into p40] [files]` brings a shelf's files into the current workspace as opened files.

1. Each file is opened in the target pending change with the shelf's action, as `checkout`, `add`, `delete` or `move` would, including taking the lock on an exclusive file.
2. The shelved content is written to the workspace, writable.
3. The opened file's base is the shelf's base change.

What happens next depends on how the workspace stands against that base.

| Workspace has | File is | Result |
| --- | --- | --- |
| The shelf's base | Not opened | The shelved content, ready to work on. |
| A newer revision | Not opened, `Text` | The shelved content, marked as needing resolve against the newer revision. |
| A newer revision | Not opened, `Exclusive` | Refused, naming the changes in between. `-Force` takes the shelved content with the newer revision as its base, discarding those changes when submitted. |
| Anything | Already opened | Refused unless `-Force`, which for `Text` schedules a resolve with the shelf's base as the base and for other files replaces the local copy. |

The shelf stays after an unshelve. Several people can unshelve the same one.

## Shelves and locks

- A shelf never holds a lock. The lock belongs to the opened file.
- `shelve` alone keeps the file opened, so the lock stays.
- `shelve -Revert` closes the file, so the lock is released, and someone else can take it. Unshelving later is then the newer-revision row of the table above if they submitted.

## Submitting a shelf

`crumb submit -Shelf p31` submits a shelf's content straight from the server, with no workspace files involved. It needs every shelved file's base to be the head, and the pending change's files not to be opened elsewhere in a conflicting way. This is what a review tool or a build machine calls once a shelf has passed its checks.

## Housekeeping

`crumb shelves [-User name] [-Stream path]` lists shelves with their owner, age, file count and size. `crumb shelve -Delete p31` removes one. A shelf untouched for longer than the server's `Shelf.WarnAfterDays` is listed in `crumbd report`, and is never deleted on its own.
