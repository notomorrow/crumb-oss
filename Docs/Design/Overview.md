# Overview

> What Crumb is, the principles every design question goes back to, what is left out, the programs, and the vocabulary.
>
> **Build step:** All
>
> **Related:** [Depot](Depot.md), [Workspace](Workspace.md), [Plan](Plan.md)

Crumb is a centralized version control system for game projects. One server holds every revision of every file. A workspace on a person's machine holds one revision of the files they asked for, read-only until they check a file out. Changes are submitted to the server as atomic, numbered changelists. It is built for a repository that is mostly large binary assets by size and mostly text by file count, which is what a game project is.

## Principles

1. **The server is the only truth.** History, pending changes, checkouts, locks and shelves live on the server. A workspace is a cache with a list of what it holds, and it can be thrown away and rebuilt.
2. **Nobody edits what they haven't checked out.** Files are read-only on disk until checked out, so the server knows who is working on what before they finish, and an unmergeable file can be locked before two people waste a day on it.
3. **Big files cost what they change, not what they weigh.** Content is hashed, split into chunks and stored once. A workspace downloads only the revision it needs and keeps no second copy. A file is never held whole in memory.
4. **A submit is atomic and cheap to commit.** All content is uploaded first, then one transaction publishes the changelist. Nobody ever sees half a change, and the server's write lock is held for milliseconds.
5. **Plain and inspectable.** Text config in CDF, one SQLite file of metadata, chunks named by their hash. An admin can back it up with file copies and check it with one command.
6. **Stands alone.** Crumb depends on no other project of ours. It builds from its own repository and a handful of third-party libraries, and it serves any project, not one engine.

## The programs

- **`crumbd`** is the server. It owns a server root folder holding the metadata database and the chunk store, and it listens on TCP port 2786.
- **`crumb`** is the command line client. Every command is an applet, so `crumb checkout Source/Core/Hash.hpp` runs `CheckoutApplet`.
- **`crumbui`** is the desktop client, built on wxWidgets over the same library as `crumb`. See [Desktop client](Gui.md).
- **`Crumb.Client`** is the library under `crumb` and `crumbui`. Any tool can link it, such as a game editor that checks assets out on first edit and shows who holds a lock.

```
 workspace (one per person per stream)                server root
 +-------------------------------+                    +----------------------------------+
 | files, read-only until opened |                    | Meta/Crumb.db   SQLite, WAL      |
 | .crumb/Workspace.cdf          |    TCP 2786, TLS   |   streams, files, revisions,     |
 | .crumb/State.db   have list   | <----------------> |   changes, opened, locks, shelves|
 | .crumb/Cache/     chunk cache |   framed messages  | Chunks/         by BLAKE3 hash   |
 +-------------------------------+                    +----------------------------------+
        crumb / Crumb.Client                                     crumbd
```

## Vocabulary

These are the names to use in code, messages and docs.

| Name | Meaning |
| --- | --- |
| Depot | A top-level project on a server, such as `//Game`. Holds streams. |
| Stream | A branch of a depot, such as `//Game/Main`. Has at most one parent stream. |
| Depot path | A file's full server path, `//Depot/Stream/Folder/File.ext`. |
| Revision | One submitted state of one file. Named by the change that made it, `File.ext@1204`. |
| Change | A submitted changelist. Numbered from 1, dense, in commit order, server-wide. |
| Pending change | A changelist not yet submitted. Named `p` plus a number, such as `p31`. Every workspace also has a `default` one. |
| Workspace | A registered client folder bound to one stream, with a view of which paths it wants. |
| Have list | What a workspace holds: for each file, the change it was synced at. |
| Checkout | Opening a file for edit. The file becomes writable and the server records it as opened. |
| Opened | A file that is in a pending change with an action: Edit, Add, Delete, MoveAdd, MoveDelete or Integrate. |
| Exclusive | A file type flag. Checking the file out takes a lock, so one workspace at a time can edit it. |
| Shelf | A copy of a pending change's files stored on the server without being submitted. |
| Merge | Bringing changes from one stream into another through a pending change. |
| Integration | The record that a range of a source file's history has been merged into a target file. |
| Resolve | Deciding the content of a file whose base is out of date or that a merge changed on both sides. |
| Content | The bytes of one file revision, named by their BLAKE3 hash, the content id. |
| Chunk | A piece of a content, 256 KiB to 4 MiB, stored once on the server under its own hash. |
| Stack | A named line of releases from one stream, such as `beans`. |
| Pancake | A version tagged on a submitted change of a stack, such as `beans@1.4.0`. The client builds it, never the server. |
| Recipe | The `Pancake.cdf` at a stream's root, which says how to build its pancakes. |

## Left out

Crumb leaves these out on purpose. Each can be argued back in through [Open questions](Plan.md#open-questions).

- **Distributed history.** No local commits, no clones with history, no offline submit.
- **Perforce's client view mappings.** A workspace maps one stream to one root folder, with include and exclude patterns. No remapping of depot folders to other local folders.
- **Per-file revision numbers as identity.** `#3` is accepted as a way to name the third revision, but a revision's identity is its change number.
- **Delta storage for text.** Every revision is stored whole, compressed, and deduplicated by content. Chunking gives large files their savings.
- **Symbolic links, keyword expansion and file attributes** beyond the executable bit.
- **Triggers and server-side scripting.** A change feed that outside tools can poll comes before any hook system.
- **Replication and edge servers.** One server. A read-only chunk proxy for a remote office is the first step if it is ever needed.
