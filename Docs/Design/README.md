# Crumb design docs

The design for Crumb, a centralized version control system in the Perforce mould, written in C++23. One topic per file: every doc opens with a scope line, the build step that builds it and its related docs.

## How to use these docs

1. Read [Overview](Overview.md) once for what Crumb is, its principles, what is left out and the vocabulary.
2. Find the topic in the map below and read its doc, then the docs in its **Related** line only if the task crosses into them.
3. For any code change, follow [Code and build](Code.md), which holds the code style.
4. If a task would settle anything under [Open questions](Plan.md#open-questions), raise it instead of deciding silently.

## Map

| Doc | Covers |
| --- | --- |
| [Overview](Overview.md) | What Crumb is, the principles every design question goes back to, what is left out, the programs, and the vocabulary. Read first. |
| [Depot](Depot.md) | Depot paths, streams, files, revisions, changelists, file types, revision specifiers and the server's metadata tables. |
| [Storage](Storage.md) | Content hashing, chunking of large files, the chunk store, compression, transfer, integrity and garbage collection. |
| [Workspace](Workspace.md) | The client's folder and its state, read-only files, checkout, exclusive locks, sync, reconcile and the submit sequence. |
| [Shelving](Shelving.md) | Storing a pending change's files on the server without submitting, and unshelving them anywhere. |
| [Merging](Merging.md) | Stream to stream merges, integration history, picking the base, resolve, the text merge and binary files. |
| [Pancakes](Pancakes.md) | Releases: stacks, versions tagged on changes, the recipe that builds one on the client, and how an app updates itself. |
| [Protocol](Protocol.md) | Transport, framing, sessions, authentication, permissions and the message list. |
| [Commands](Commands.md) | The `crumb` and `crumbd` command lines. |
| [Desktop client](Gui.md) | `crumbui`, the wxWidgets desktop program: its layout, pages, dialogs, threading and build. |
| [Code and build](Code.md) | The code Crumb starts from, the libraries it uses, the modules, the code style and the build. |
| [Plan](Plan.md) | Build order with an exit test per step, and the open questions. |
