# Plan

> Build order with an exit test per step, and the open questions.
>
> **Build step:** All
>
> **Related:** [Overview](Overview.md), [Code and build](Code.md)

Each step ends with something that runs and a test that proves it. A step doesn't start until the one before passes its exit test.

## 1 Skeleton

The repository, presets, `vcpkg.json`, the foundation library copied in and renamed as the `Core` module, the five Crumb modules, and both executables running an applet.

**Exit:** `crumb version` and `crumbd version` build and run on macOS, Windows and Linux from a clean clone, and an empty doctest target runs per module.

## 2 Content

`ContentHash` and `ContentHasher`, the chunker, zstd per chunk, `ChunkStore` with the small-chunk database and loose files, and the Core additions for read-only files and listing.

**Exit:** A 10 GiB generated file is chunked, stored and read back identical with memory use under 256 MiB. Inserting 1 KiB near its start stores under 16 MiB of new chunks. Storing the same file twice stores nothing the second time.

## 3 Depot and first submit

`Database`, the metadata tables, framing and messages, sessions with token login on loopback, `crumbd init`, `serve` and `depot create`, and on the client `workspace create`, `add`, `submit`, `sync`, `log`, `describe` and `print`, with the default pending change only.

**Exit:** Two workspaces on one machine. The first adds a real game project, source and content, and submits. The second syncs and matches it byte for byte. Killing the client during upload and submitting again finishes without sending stored chunks twice. Killing the server during commit leaves either the whole change or none of it.

## 4 Checkout discipline

Read-only files, `checkout`, `delete`, `move`, `revert`, numbered pending changes, `status`, `reconcile`, `diff` with `DiffText`, exclusive locks with `lock`, `unlock` and `opened`, and out of date submits with resolve after sync using `MergeText`.

**Exit:** A scripted two-user session: both check out a text file, the second submit is refused, syncs, resolves automatically and submits. A second checkout of an exclusive file is refused with the holder's name. A file edited without checkout is reported as hijacked and picked up by `reconcile`.

## 5 Shelving

`shelve`, `unshelve`, `shelves`, `File@p31` in `diff` and `print`, `shelve -Revert`, and `submit -Shelf`.

**Exit:** Work shelved in one workspace is unshelved in another and submitted from there, with every row of the unshelve table in [Shelving](Shelving.md#unshelve) covered by a test. A shelf of a large file that differs from head by one chunk uploads one chunk.

## 6 Streams and merging

`stream create`, `list`, `close` and `switch`, integration records, `PlanMerge`, `merge`, the full `resolve` with tools, move following, and `filelog`.

**Exit:** A test builds two streams with edits, adds, deletes and moves on both sides, merges down and back up, and checks every row of the plan table in [Merging](Merging.md#the-plan-for-one-file). A second merge with no new changes opens nothing. A cherry-pick followed by a full merge doesn't apply the picked change twice.

## 7 Hardening

TLS, password hashing, permissions, the type map, `KeepHead`, `gc`, `verify`, `backup`, `obliterate`, `report`, request size limits, and fuzzing of the frame and message readers.

**Exit:** The server survives a fuzzer on its socket under ASan for an hour. A restore from `backup` passes `verify`. A user without read permission on a path can't learn that it exists through any message.

## 8 In use

A real project moved onto a Crumb server and worked on daily, and then whatever the first weeks of use ask for: chunk packs, a chunk proxy, a change feed, an importer from git, IPv6.

**Exit:** A team works in Crumb for a month without going around it.

## Alongside: Desktop client

`crumbui`, as [Desktop client](Gui.md) describes it. It is not in the sequence above: it can be built once step 3 passes, and it gains each later step's commands after that step's exit test.

**Exit:** Against a server started with `crumbd serve` on loopback, and using only the GUI: connect with a token, create a depot, create a workspace, add a folder of files, submit it, see the change in History, open a second workspace and sync it, and find the two folders identical. The window stays responsive during the submit and the sync.

## Alongside: Pancakes

Stacks, pancakes and the client that builds them, as [Pancakes](Pancakes.md) describes. It can be built once step 3 passes.

**Exit:** Against a server started with `crumbd serve` on loopback, and using only `crumb`: create a stack, publish a change, install it into a folder, publish a later change, and update the folder to it while the installed program is still closing. A file the program wrote into its folder is still there. Withdrawing the later pancake brings the folder back to the first.

## Open questions

These are decided provisionally in the docs so the design is whole. Each is the user's to confirm or change before the step that builds on it.

1. **SQLite for metadata.** It gives transactions, online backup and a query language for nothing, and a team of hundreds is well inside its limits with one writer. The alternative is a store of Crumb's own, which is months of work and risk for no feature. Decides step 3.
2. **The have list in the workspace.** Perforce keeps it on the server, which lets an admin see what every workspace holds and costs a row per file per workspace. Crumb keeps it local for offline `status` and a lighter server. Decides step 3.
3. **Streams, not path branching.** Perforce's classic model branches any folder to any other. Crumb has streams only, which is simpler to plan merges for and to explain. Decides step 6.
4. **Pending changes as `p31`.** Perforce numbers pending and submitted changes from one counter and renumbers on submit. Crumb keeps two series so a submitted number never changes meaning. Decides step 4.
5. **Namespace `CR`.** Short, with `CR_` for macros. The alternative is `Crumb` and `CRUMB_`. Decides step 1.
6. **TLS in the server.** The alternative is no encryption in Crumb and a VPN or SSH tunnel around it, which drops mbedTLS and leaves security to the network. Decides step 7.
7. **Binary means exclusive by default.** It protects artists from lost work and annoys anyone with a mergeable binary format until the type map names it. The alternative is exclusive only where the type map says so. Decides step 4.
8. **Chunk sizes.** 256 KiB, 1 MiB and 4 MiB are a starting point. Step 2 should measure real game assets across revisions before the constants are frozen into a server.
9. **Importing git history.** Step 8 lists an importer as optional. Starting a project from a snapshot is far less work.
10. **wxWidgets from the system or vcpkg.** `crumbui` takes wxWidgets from wherever `find_package` finds it, with vcpkg as an optional feature, since building it from source adds many minutes to a first build. The alternative is vcpkg only, which pins the version and matches every other library. Decides the desktop client.
