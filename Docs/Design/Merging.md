# Merging

> Stream to stream merges, integration history, picking the base, resolve, the text merge and binary files.
>
> **Build step:** [6 Streams and merging](Plan.md#6-streams-and-merging)
>
> **Related:** [Depot](Depot.md), [Workspace](Workspace.md), [Shelving](Shelving.md)

Two things in Crumb are merges. A resolve after sync merges someone else's submit into an opened file in the same stream. A stream merge brings changes from one stream into another. Both end in the same per-file resolve, with a base, theirs and yours.

## A merge is a pending change

`crumb merge -From //Game/Dev[@change]` runs in a workspace of the target stream. Nothing is published by it. It opens files in a pending change with action Integrate, the person builds and tests the result, and `submit` publishes it like any change. It can be shelved and reviewed first.

1. The server plans the merge, file by file, from integration history.
2. Files that need no decision are opened with their result already chosen.
3. Files changed on both sides are opened as needing resolve.
4. `crumb resolve` settles those, and `submit` writes the revisions and the integration records in one transaction.

`-Change 1204` merges one source change alone, a cherry-pick. `-Preview` prints the plan and opens nothing.

## Integration history

An integration row says that a source file's changes in a range, after `FromChange` up to `ToChange`, are now in a target file as of the target's change. It also says how it was resolved: Copy, Merge, Ignore or Branch. Creating a stream writes Branch rows, which is why the first merge back has a base.

Rows are per file and directional, and a merge reads them in both directions. If Main was merged into Dev at 1100, then Dev at 1100 already contains Main up to that point, and a later merge of Dev into Main must not offer those changes back.

## The plan for one file

For each source file with revisions the target doesn't have yet:

- **Theirs** is the source revision at the merge's change.
- **Base** is the newest point where the two files were known to hold the same history: the source revision at the last `ToChange` integrated into the target, or the target revision last integrated into the source, whichever is newer. For a cherry-pick of change N the base is the source just before N.
- **Yours** is the target's head, which the workspace must have.

| Source since base | Target since base | Result |
| --- | --- | --- |
| Changed | Unchanged | Copy. The target takes theirs. Content ids make this free of transfer to the server. |
| Unchanged | Any | Nothing to do. |
| Changed | Changed, same content | Nothing but the record. |
| Changed | Changed | Needs resolve. |
| Added | Absent | Opened for Branch. |
| Deleted | Unchanged | Opened for Delete. |
| Deleted | Changed | Needs resolve: keep yours or accept the delete. |
| Changed | Deleted | Needs resolve: stay deleted or bring theirs back. |
| Moved | Unchanged or changed | The move is applied to the target file, then the content row above applies. |

Moves are followed through the MoveAdd revision's source file, so an edit in one stream reaches a file that was renamed in the other.

## Resolve

`crumb resolve [files]` settles each file that needs it.

- **`-Auto`**, the default, merges `Text` files and accepts the result when there are no conflicts. A file with conflicts is left needing resolve.
- **`-Theirs`** and **`-Yours`** take one side whole.
- **`-Markers`** writes the merged text with conflict markers into the file and marks it resolved, for people who fix conflicts in their editor.
- **`-Tool`** runs the merge tool for the file's type and takes its output if it exits with 0.

Resolving records, per opened file, the new base and how it was settled, on the server. Two cases can't be resolved and are reverted instead: an edit to a file someone else deleted, and an add of a path someone else added first. Submit refuses a change with any file still needing resolve.

## The text merge

`MergeText` in `Crumb.Common` is a three-way line merge.

- Lines are compared after LF normalisation. Both diffs, base to yours and base to theirs, use Myers' algorithm on lines interned to integers.
- Regions changed on one side only take that side. Regions changed identically on both sides are taken once. Overlapping regions that differ are conflicts.
- Changes that touch but share no base line merge cleanly, where git and diff3 would report a conflict. An insert conflicts with the other side only when it falls strictly inside the other side's changed range, or when both sides insert different text at the same point. This was chosen over git's rule on 2026-12-11.
- A conflict is written as `<<<<<<< yours`, `||||||| base`, `=======`, `>>>>>>> theirs`, with the change numbers after the labels.
- The same diff drives `crumb diff`, which prints unified diffs.

## Binary files

Crumb never merges `Binary` content itself.

- **Locks stop the conflict inside a stream.** That is what `Exclusive` is for.
- **Across streams, someone picks.** When a binary file changed on both sides, resolve shows both revisions with their authors, changes and sizes, and takes `-Theirs`, `-Yours` or a tool's output.
- **Merge tools by type.** The workspace or server config names a command per pattern. Crumb fetches base and theirs into `Tmp/`, runs the command with `ChildProcess`, and reads the output file.

```
MergeTools = {
	"*.level" = "LevelMerge -Base {Base} -Theirs {Theirs} -Yours {Yours} -Out {Out}"
}
```

- **Warn early.** `merge -Preview` lists every binary file changed on both sides, and `crumb status` in a child stream can show which exclusive files the parent has changed since the last merge, so a conflict is seen while it is still one file.
