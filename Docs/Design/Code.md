# Code and build

> The code Crumb starts from, the libraries it uses, the modules, the code style and the build.
>
> **Build step:** [1 Skeleton](Plan.md#1-skeleton)
>
> **Related:** [Overview](Overview.md), [Protocol](Protocol.md), [Plan](Plan.md)

Crumb is a standalone C++23 project. It has no dependency on any other project of ours, at build time or after.

## The foundation library

Crumb's `Core` module provides the small C++23 foundation library shared across the server, client, CLI and GUI modules, in namespace `CR` with the `CR_` macro prefix.

| Crumb needs | `Core` gives |
| --- | --- |
| Commands and their arguments | `Applet` (`CR_DECLARE_APPLET` / `CR_DEFINE_APPLET`) and `Arg<T>`. `PrepareApplet` finds `argv[1]` as an applet, ignoring case and with `Applet` appended, merges arguments and prints `-help`. |
| Errors | `Result<T>`, `Error`, `CR_MAKE_ERROR`, `CR_TRY` and `CR_TRY_ASSIGN`. Exceptions stay off. |
| Text and containers | `String`, `StringView`, `Array`, `HashMap`, `HashSet`, `Span`, `Optional`, `Variant`, `Format`. |
| Files and compression | `File`, `FileSystem` (`RenameFile` replacing in one step, `GetWriteTime`, `SetWriteTime`, `CreateFolders`, read-only helpers, recursive listing), `Path`, `ByteReader`, `ByteWriter`, `Zstd`. |
| Config and output | The CDF text format for `Workspace.cdf`, the server's config, the type map and permissions. `JSON` for `-Json` output. |
| Sockets | `NetSocketTCP` and `NetAddress`. |
| Threads and locks | `Thread<>`, `TaskSystem`, `SpinLock`, `UniqueLock`, `SharedLock`, `CountingSemaphore`. |
| Child processes | `ChildProcess`, for merge tools. |
| Ids and enums | Strict `enum class` ids, `CR_DECLARE_ENUM` / `CR_DECLARE_FLAGS`, and `UUID` for the server id. |
| Logging, asserts, tests | `LogChannel`, `CR_ASSERT`, doctest under `Tests/`. |

## What has to be added

| Need | Where it goes |
| --- | --- |
| Setting and reading a file's read-only state | `SetFileReadOnly` and `IsFileReadOnly` in `Core/IO/FileSystem`. |
| Listing every file under a folder with size and write time | `Core/IO/FileSystem`. |
| A byte writer to pair with `MemoryByteReader` | `Core/IO/ByteWriter.hpp`. |
| Zstd | `Core/IO/Zstd`, next to `LZ4`, over the zstd library. |
| A cryptographic hash | BLAKE3 through vcpkg, wrapped by `ContentHash` and `ContentHasher` in `Crumb.Common`. |
| A transactional store | SQLite through vcpkg, wrapped by `Database` and `Statement` in `Crumb.Common`. Nothing else includes `sqlite3.h`. |
| TLS | mbedTLS through vcpkg, wrapped by `SecureSocket` over `NetSocketTCP` in `Crumb.Common`. |
| Password hashing | Argon2 through vcpkg, in `Crumb.Server` only. |
| IPv6 | `NetSocketTCP` listens and connects over IPv6. `NetAddress` is still IPv4 only. |

## Modules

| Module | Depends on | Holds |
| --- | --- | --- |
| `Core` | zstd | The foundation library above. Knows nothing about version control. |
| `Crumb.Common` | Core | `ContentHash`, the chunker, depot paths and patterns, revision specifiers, file types, wire messages and framing, `SecureSocket`, `Database`, `DiffText` and `MergeText`. |
| `Crumb.Server` | Crumb.Common | `Depot` (the metadata and its transactions), `ChunkStore`, `Session`, one request handler per message group, garbage collection and verify. |
| `Crumb.Client` | Crumb.Common | `Connection`, `Workspace`, `HaveList`, `Transfer`, and one function per operation (`SyncFiles`, `CheckoutFiles`, `SubmitChange`, `ShelveFiles` and the rest) returning `Result`. No printing. |
| `Crumb.Cli` | Crumb.Client | The `crumb` applets. Each parses its arguments, calls one client operation and prints. |
| `Crumb.Daemon` | Crumb.Server | The `crumbd` applets. |
| `Crumb.Gui` | Crumb.Client, wxWidgets | The `crumbui` desktop client, as [Desktop client](Gui.md) lays it out. Optional: built when wxWidgets is found. |

`crumb` and `crumbd` are each a small `main` that sets the main thread id, calls `PrepareApplet`, starts a `TaskSystem` and calls `RunPreparedApplet`.

```
crumb/
	CMakeLists.txt  CMakePresets.json  vcpkg.json  .clang-format
	cmake/
	Docs/Design/
	Source/Core/
	Source/Crumb/Common/  Server/  Client/  Cli/  Daemon/  Gui/
	Source/Launch/CrumbMain.cpp  CrumbDaemonMain.cpp  CrumbGuiMain.cpp
	Tests/Core/  Tests/Crumb/Common/  Server/  Client/
```

## Code style

The style is the one the starting code is written in, so old and new code read the same.

- **Formatting.** Tabs at width 4, Allman braces, `namespace CR {` with the brace on the same line, one argument per line when a call wraps. `.clang-format` enforces it.
- **Names.** Types, functions and methods are PascalCase. Locals and parameters are snake\_case, with `out_` on output parameters. Private members are `mFoo`, `mpFoo` for pointers and `mbFoo` for bools. Public struct fields are PascalCase with `p` and `b` prefixes. Constants are `kFoo`, statics `sFoo`, globals `gFoo`, thread locals `tFoo`.
- **Globals by family.** Arguments are `gArgSubmitDescription`.
- **Enums** are `enum class EFoo` with PascalCase values, such as `EFileAction`, `EFileType`, `EMessageType`, `EErrorCode`, `EChunkCodec` and `EResolveType`. A flag enum is declared with `CR_DECLARE_FLAGS`, as `EFileTypeFlags` is.
- **Strict ids.** `ChangeId`, `PendingChangeId`, `FileId`, `StreamId`, `DepotId`, `WorkspaceId` and `UserId` are each `enum class X : uint64;`, never an alias.
- **No type prefix.** The namespace says it. It is `CR::Workspace`, `CR::ChunkStore` and `CR::Depot`.
- **Own types over the standard ones.** `String` and `StringView`, `Optional`, `Variant`, `Function` and `FunctionRef`, `SpinLock` with `UniqueLock` and `SharedLock`, `Thread<>`. No iostreams, no `std::function`, no `std::mutex`, no `std::thread`. Bytes are copied with `Memory::Copy` and its family.
- **Errors.** A function that can fail returns `Result`. No exceptions, and never `value()`.
- **Comments.** Doc comments on declarations, one or two plain sentences. None inside function bodies. Several fields are described as a list, one `- Name : description` line each.
- **Files.** One class or one concept per file, with file-local helpers in an anonymous namespace at the top of the `.cpp`.
- **Spacing.** A blank line between the steps of a function, before each control block that follows other statements, and before a `return` that follows other statements.

```cpp
namespace CR {





Result<Array<OpenedFile>> CheckoutFiles(
	Workspace& workspace,
	Connection& connection,
	Span<const String> paths,
	PendingChangeId change,
	bool sync_first);

} // namespace CR
```

## Rules specific to Crumb

- **The server never trusts the client.** Every hash is recomputed on arrival, every path is validated and permission-checked, and every size in a frame is bounded before anything is allocated.
- **No lock is held across I/O.** The database's writer lock is the one place a `std::shared_mutex` is right, with a doc comment saying so, and it is held only for a transaction.
- **Local state changes last.** A client operation changes the workspace only after the server has accepted the request, and writes the have list in the same step as the file it describes.
- **Every operation is tested against a real server.** Client tests start a `Crumb.Server` on a loopback port with a temporary root, so the tests exercise the protocol and not a fake.

## Build

The build is CMake presets, `<platform>-debug`, `<platform>-dev` and `<platform>-shipping` for Windows, Linux and macOS. `vcpkg.json` lists zstd, blake3, sqlite3, mbedtls, argon2 and doctest.

```
cmake --preset macos-dev
cmake --build --preset macos-dev
ctest --preset macos-dev
```
