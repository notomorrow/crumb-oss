# Protocol

> Transport, framing, sessions, authentication, permissions and the message list.
>
> **Build step:** [3 Depot and first submit](Plan.md#3-depot-and-first-submit) · [7 Hardening](Plan.md#7-hardening)
>
> **Related:** [Storage](Storage.md), [Workspace](Workspace.md), [Code and build](Code.md)

## Transport

A client opens TCP connections to the server on port 2786 through `NetSocketTCP`. From step 7 each connection is wrapped in TLS 1.3, and until then the server listens on loopback only. A command uses one connection for its requests and opens more for chunk transfer.

The server runs one `Thread<>` per connection, each blocking on its socket. That is right for a team of tens to a few hundred, since the work per request is a database read or a chunk copy, and it keeps the server simple. Chunk hashing on the server runs on the task system.

## Frames

Everything on a connection is a frame: a 16 byte header and a payload. All integers are little-endian.

```cpp





struct FrameHeader
{
	uint32 Size = 0;
	EMessageType Type = {};
	EFrameFlags Flags = {};
	uint64 RequestId = 0;
};
```

- **One type per exchange.** A request and every frame of its response carry the same message type, and the direction tells them apart. `Type` and `Flags` are 16 bits each, which makes the header 16 bytes.
- **Request and response.** The client sends one request frame and reads response frames until one arrives without `More`. `BeginSubmit` is the one request sent as several frames, since a large file's chunk list doesn't fit in one. A client may send its next request before the last answer arrives, and the server answers in order. A file listing or a chunk download is many frames of one response.
- **Bounded.** A payload is at most 8 MiB, enough for one chunk at its maximum size plus its header. Anything larger is a stream of frames.
- **Bounded reads.** A reader checks every length against a maximum for its field and against the bytes left before it allocates. Names are at most 256 bytes, secrets 1 KiB and other text 64 KiB.
- **Messages are structs.** Each message is a struct with a `Write(ByteWriter&)` and a `Read(MemoryByteReader&)`, written by hand, field by field. Strings are a `uint32` length and UTF-8 bytes. No struct is copied to the wire as raw memory.
- **Errors.** A failed request answers with one `Error` frame holding an `EErrorCode`, a message and the paths at fault. A file refused because someone else holds its lock, or because an exclusive file isn't at head, is not an error: it comes back refused in its own record, with the holder's name and since when, and the rest of the request goes ahead. The client turns it into a `CR::RemoteError`, derived from `Error`, and a lost connection or a garbled frame becomes one too with the code `None`, so commands can test the code for cases such as out of date or locked by another.

## Sessions

1. **Hello.** The client sends its protocol version and the oldest it speaks. The server answers with its own, its release name, its server id, and the chunker's settings. A mismatch ends the connection with a message that says which side to upgrade.
2. **Authenticate.** The client sends a token. Without one, `crumb login` sends a user name and password over the connection and receives a token, stored in the user's config folder with owner-only permissions.
3. **Use a workspace.** The client names its workspace. The server checks the owner and binds the session to it, so every later request is on behalf of that workspace.

Transfer connections do steps 1 and 2 and then only chunk messages.

## Authentication and permissions

- **Passwords** are stored as Argon2id hashes. Tokens are 256 random bits, stored hashed, with an expiry and a revoke command.
- **Permissions** are ordered rows of user or group, level and depot path pattern, later rows winning, with levels `None`, `Read`, `Write` and `Admin`. They are checked on the server for every path a request touches, and a path a user may not read is absent from every listing.
- **Until step 7** there is one level: any user with a token may do anything. The check is called from the first day and always says yes, so no request handler changes later.

## Messages

| Group | Messages |
| --- | --- |
| Session | `Hello`, `Login`, `Logout`, `UseWorkspace` |
| Workspaces | `CreateWorkspace`, `UpdateWorkspace`, `DeleteWorkspace`, `ListWorkspaces` |
| Reading history | `ListFiles`, `ListChangedFiles`, `ListChanges`, `DescribeChange`, `FileLog`, `ResolveRevisions` |
| Opening | `OpenFiles`, `MoveFiles`, `RevertFiles`, `ReopenFiles`, `ListOpened`, `LockFiles`, `UnlockFiles` |
| Pending changes | `CreatePendingChange`, `UpdatePendingChange`, `DeletePendingChange`, `ListPendingChanges` |
| Content | `GetChunkLists`, `HasChunks`, `PutChunks`, `GetChunks` |
| Submit | `BeginSubmit`, `CommitSubmit`, `SubmitShelf` |
| Shelves | `ShelveFiles`, `ListShelves`, `DescribeShelf`, `DeleteShelf`, `UnshelveFiles` |
| Streams and merging | `CreateStream`, `ListStreams`, `CloseStream`, `PlanMerge`, `ScheduleResolve`, `RecordResolve` |
| Pancakes | `CreateStack`, `ListStacks`, `PublishPancake`, `ListPancakes`, `GetPancake`, `WithdrawPancake` |
| Admin | `CreateUser`, `SetPermissions`, `SetTypeMap`, `GetServerInfo` |

Every request that changes state is safe to send again. `OpenFiles` on an already opened file succeeds, `PutChunks` of a stored chunk succeeds, and a submit carries a key the client chose, a UUID stored on the change, so a retry after a lost answer finds the change already submitted and returns its number. The pending change id can't do that job, since the default pending change never goes away.

`Source/Crumb/Common/Protocol/Exchanges.hpp` is the reference for every exchange: its frames, which carry `More`, and the errors it can answer with.
