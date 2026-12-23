# Storage

> Content hashing, chunking of large files, the chunk store, compression, transfer, integrity and garbage collection.
>
> **Build step:** [2 Content](Plan.md#2-content)
>
> **Related:** [Depot](Depot.md), [Protocol](Protocol.md), [Workspace](Workspace.md)

Large binary files are the reason Crumb exists, so content is designed around them. A 20 GiB file goes through the same path as a 2 KiB one, and neither is ever read whole into memory.

## Content ids

A content is the bytes of one file revision. Its id is the BLAKE3 hash of those bytes, 256 bits, held in `ContentHash`. For a text file the bytes hashed are the stored form, with LF line endings.

Two revisions with the same bytes share one content, on any path, in any stream. That is what makes branching a stream free, and a revert to an old revision or a copy of an asset cost nothing to store.

## Chunks

A content is stored as a list of chunks. A chunk is named by the BLAKE3 hash of its uncompressed bytes.

- **Small files are one chunk.** A file up to 256 KiB is one chunk whose hash is the content id, with no chunk list.
- **Large files are cut by content.** A file over 256 KiB is cut with FastCDC, a rolling gear hash that puts boundaries where the bytes say, not at fixed offsets. Chunks are at least 256 KiB, 1 MiB on average and at most 4 MiB. An insert near the start of a file shifts every later byte, and the boundaries shift with it, so the chunks after the edit are found again by hash.
- **What that buys.** A new revision of a file stores and transfers only the chunks that changed. It works where an edit is local in the file, as in uncompressed textures, audio, level data and block-structured archives. A format that recompresses the whole file on save, such as PNG, shares nothing between revisions and simply stores whole, which is the same as having no chunking.
- **Constants are part of the format.** `ChunkerSettings` holds the three sizes, a normalization level and the seed the gear table is generated from, and they are fixed for a server. A client is given them in the handshake, since different cuts would stop chunks matching.
- **Every content has a chunk.** An empty file is one chunk of no bytes. The store skips the chunk list when a content has exactly one chunk, whose hash is the content id.

```cpp




struct ContentChunk
{
	ContentHash Hash;
	uint64 Offset = 0;
	uint32 Size = 0;
};
```

## Hashing and chunking a file

The client reads the file in windows of 64 MiB, so memory use doesn't grow with the file. It reads rather than maps, since a mapped file that an editor or a build shortens meanwhile would stop the program instead of failing the command. Cutting is one pass, and chunk hashing runs on the task system, a chunk per task. Each chunk's bytes are handed to the caller in order on the calling thread, and the caller compresses them, on tasks of its own when it wants to. The content id comes from the same pass. A 10 GiB file is about ten thousand chunks, and its chunk list is under half a megabyte.

## Compression

Each chunk is compressed on its own with zstd at level 3, on the client before upload. A chunk that shrinks by less than 5 percent is stored raw, so data that is already compressed costs no decode time later. The codec is a field of the chunk, `None` or `Zstd`.

## The chunk store

The server keeps chunks under `Chunks/` in the server root.

- **Small chunks in a database.** A chunk whose stored size is under 64 KiB goes in `Chunks/Small.db`, a SQLite file keyed by hash. Source trees are hundreds of thousands of tiny files, and one database handles them far better than one file each.
- **Large chunks as files.** Anything else is a file at `Chunks/ab/cd/<hash>`, written to a temporary name and renamed into place, so a chunk file is either absent or whole.
- **Packs later.** When loose files become a burden, sealed chunks move into append-only pack files with a sorted table of contents. The `Chunks` table already records where each chunk lives, so nothing above the store changes.

`ChunkStore` is the one class that knows any of this. Its interface is `Has`, `Get`, `Put` and `Remove` by hash, with `Sync` to flush small chunks to disk. A loose chunk is on disk when `Put` returns, and the server calls `Sync` before the transaction that records a content, so a power loss can't leave a revision naming a chunk that was lost.

## Transfer

Transfer is by chunk, in both directions, over several connections at once.

- **Upload.** The client sends the chunk hashes of what it wants to store, and the server answers with the ones it lacks. Only those are sent. An upload that dies is resumed by asking again, since every chunk that arrived is already there.
- **Download.** The client asks for the chunk lists of the contents it needs, takes what it can from its own cache, and requests the rest. Each file is assembled in `.crumb/Tmp/`, checked against its content id, and renamed into place.
- **Parallel.** A transfer opens up to `Transfer.Connections` connections, 8 by default, and spreads chunks across them. Many small chunks are batched into one message.
- **Staging.** An uploaded chunk that no revision or shelf uses yet is staged, with the time it arrived. A submit or shelve that follows makes it permanent. Staged chunks nobody claims are collected after 7 days.

## The workspace keeps one copy

A workspace holds the synced file and nothing else, as Perforce does. There is no pristine second copy, so a 200 GiB workspace takes 200 GiB. Revert and diff fetch what they need from the server.

`.crumb/Cache/` holds recently transferred chunks up to `Cache.MaxSize`, 4 GiB by default, evicting the least recently used. It makes revert, resolve and switching between two changes quick, and it can be deleted at any time.

## Integrity

- **Checked on arrival.** The server hashes every chunk it receives before storing it, and the client hashes every chunk and every finished file before putting it in the workspace.
- **Checked on demand.** `crumbd verify` rehashes every stored chunk and checks that every content a revision or shelf names has all of its chunks. `crumb verify` rehashes workspace files against the have list.
- **Backup.** The databases are copied with SQLite's online backup, then `Chunks/` is copied. Chunk files never change once written, so an incremental copy is safe while the server runs, as long as the database is copied first.

## Garbage collection

A chunk is live when a content names it and that content is named by a revision or a shelved file, or when it is staged and younger than 7 days. `crumbd gc` marks from those roots and removes the rest. It runs online: it notes the time it started and never removes a chunk staged after that.

Content leaves history in three ways only: a shelf is deleted, a `KeepHead` file gets a newer revision, or an admin runs `crumbd obliterate` on a path. Nothing else ever removes submitted bytes.
