# Depot

> Depot paths, streams, files, revisions, changelists, file types, revision specifiers and the server's metadata tables.
>
> **Build step:** [3 Depot and first submit](Plan.md#3-depot-and-first-submit) · [6 Streams and merging](Plan.md#6-streams-and-merging)
>
> **Related:** [Storage](Storage.md), [Workspace](Workspace.md), [Merging](Merging.md), [Shelving](Shelving.md)

## Paths

A depot path is `//Depot/Stream/Path/To/File.ext`. Paths are UTF-8 with forward slashes.

- **Case is kept but not significant.** `Hash.hpp` and `hash.hpp` are the same file, since workspaces live on Windows and macOS. The server stores the path as written and a case-folded copy that carries the unique index. A rename that only changes case is stored as one `MoveAdd` revision on the same file, with the path text changed and the file itself as its source, since both sides fold to the same path.
- **Refused names.** Empty segments, `.` and `..`, control characters, a trailing dot or space, the characters Windows refuses (`<>:"|?*` and backslash), and Windows device names such as `CON` and `COM1` with or without an extension. `@` and `#` are refused too, since they start a revision specifier. A segment is at most 255 bytes and a path 4096.
- **Folding.** The folded copy uses Unicode simple case folding for ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic, and leaves other characters as they are. The set can't grow without rebuilding the unique index. Names are not normalized, so a client sends them in NFC.
- **Workspace paths.** A command takes a workspace-relative path, an absolute local path or a depot path. `...` after a folder means everything under it, as in `Content/Maps/...`, and `*` matches within one segment.

## Streams

A stream is a branch of a depot with its own copy of the file tree and at most one parent.

- **Creating one is cheap.** `crumb stream create //Game/Dev -From //Game/Main` writes one `Branch` revision row per file in a single change, each pointing at the content its source already has. No content is copied, and the change records an integration from the source so a later merge has its base.
- **One change, one stream.** A workspace is bound to one stream, and a change holds files of that stream only. A merge is a change in the target stream.
- **Parents are advice.** The parent is the default source and target of `crumb merge`, and the stream graph is drawn from it. Merging between any two streams of a depot is allowed, since the base comes from integration history, not from the graph.
- **Retiring one.** A stream is marked `Closed`, which refuses new workspaces and submits. Its history stays.

## Revisions and changes

Every submitted change gets the next number from one server-wide counter, assigned inside the commit transaction, so numbers are dense and their order is the order changes became visible.

A revision is one file's state after one change. Its key is the file and the change. It holds an action, a file type, a content id and a size.

| Action | Meaning |
| --- | --- |
| Add | The file starts, or starts again after a delete. |
| Edit | New content. |
| Delete | The file is gone from this change on. Its history stays. |
| MoveAdd | The file arrives from another path. The revision names the source file. |
| MoveDelete | The file left for another path. Always in the same change as its MoveAdd. |
| Branch | The file arrives from another stream with the source's content. |
| Integrate | Content merged in from another stream. |

The state of a stream at change `N` is, for each of its files, the revision with the highest change not above `N`, left out when that revision is a Delete or MoveDelete.

## Revision specifiers

| Form | Names |
| --- | --- |
| `File@1204` | The revision in effect at change 1204. |
| `File#3` | The file's third revision. |
| `File#head` | The latest revision. |
| `File#have` | The revision the workspace holds. |
| `File@p31` | The copy on the shelf of pending change `p31`. |
| `@1204` alone | The whole stream at that change, for `sync` and `merge`. |

## File types

A type is a base and a set of flags. `crumb add` picks one from the server's type map, then by looking at the content, and `-Type` overrides it. A revision carries its type, so it can change over a file's life.

- **`Text`.** Valid UTF-8 with no NUL byte in the first 64 KiB. Stored with LF line endings, written to the workspace with the workspace's line ending setting, and merged line by line.
- **`Binary`.** Everything else. Stored as is. Never merged by Crumb, only by a merge tool the type map names or by picking a side.

| Flag | Effect |
| --- | --- |
| `Exclusive` | Checkout takes a lock. On by default for `Binary`, and `Binary-Exclusive` turns it off. See [Workspace](Workspace.md#exclusive-locks). |
| `Executable` | Synced with the execute bit on POSIX. |
| `Writable` | Synced writable and never needs checkout to edit locally, though it still must be opened to submit. For files a tool rewrites in place. |
| `KeepHead=N` | The server keeps content for the newest N revisions only. Older ones keep their history row and lose their bytes. For large baked outputs. |

The type map is an ordered list of patterns on the server, later lines winning:

```
TypeMap = {
	"//.../*.cdf" = "Text"
	"//.../*.level" = "Binary+Exclusive"
	"//Game/.../Intermediate/Bake/..." = "Binary+KeepHead=4"
}
```

## Metadata tables

The server's metadata is one SQLite database in WAL mode, `Meta/Crumb.db`. Each id is its own strict type in code, such as `enum class ChangeId : uint64;`.

| Table | Key | Holds |
| --- | --- | --- |
| `Users` | `UserId` | Name, password hash, state. |
| `Tokens` | token hash | User, expiry. |
| `Depots` | `DepotId` | Name. |
| `Streams` | `StreamId` | Depot, name, parent, the change that created it, state. |
| `Files` | `FileId` | Stream, path, folded path (unique with stream), head change and head action for fast listings. |
| `Server` | one row | Server id, the next change number. |
| `Changes` | `ChangeId` | User, workspace, stream, time, description, the submit key. |
| `Revisions` | `FileId`, `ChangeId` | Revision number, action, type, content id, size, source file for moves. |
| `Integrations` | target `FileId`, target `ChangeId` | Source file, source change range, how it was resolved. |
| `Contents` | content id | Size and, for more than one chunk, its rows in `ContentChunks`. |
| `ContentChunks` | content id, index | Chunk hash, offset, size. |
| `Chunks` | chunk hash | Size, stored size, codec, where it is stored, when it was staged. |
| `Workspaces` | `WorkspaceId` | Name, owner, host, root, stream, view. |
| `PendingChanges` | `PendingChangeId` | Workspace, description. |
| `Opened` | `WorkspaceId`, stream path | Pending change, action, base change, type, move source. |
| `Locks` | `FileId` | The workspace holding the exclusive lock. |
| `Shelves` | `PendingChangeId` | Time, owner. |
| `ShelvedFiles` | `PendingChangeId`, stream path | Action, base change, type, content id, move source. |
| `SubmitPlans`, `SubmitPlanFiles` | submit key | A begun submit's description, files and chunk lists, kept until it commits or goes stale. |
| `TypeMap`, `Permissions` | order | Pattern rows. |
| `Stacks` | `StackId` | Name, stream, when it was created. |
| `Pancakes` | `StackId`, number | Version (unique with stack), change, user, time, notes, whether it is withdrawn. |

`Revisions` has an index on file and change descending, which answers "state at change N" and "head". `Opened` is keyed by path rather than `FileId` because an added file has no row in `Files` until it is submitted.

## Writers and readers

One connection writes, behind one lock, and a pool of read-only connections serves everything else. WAL lets readers run during a write. Every write is one short transaction: open a file, take a lock, commit a change. No transaction waits on the network.
