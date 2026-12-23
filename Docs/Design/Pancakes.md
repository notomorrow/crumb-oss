# Pancakes

> Releases: stacks, version tags, client-side build recipes, and self-updating apps.
>
> **Build step:** [Alongside: Pancakes](Plan.md#alongside-pancakes)
>
> **Related:** [Depot](Depot.md), [Workspace](Workspace.md), [Protocol](Protocol.md), [Commands](Commands.md)

A pancake is a versioned release tagged on a submitted changelist. The server only stores the tag and never runs builds. When a client wants a release, it fetches the tagged source files, runs the build recipe checked in at that changelist, and installs the output.

## Stacks and pancakes

- A **stack** is a named release channel (for example, `beans`). Stack names are unique across the server, and each stack is tied to one stream.
- A **pancake** is a single release on a stack, written `beans@1.4.0`. It records a sequential number starting at 1 for that stack, the version string, the changelist number, the publisher, the timestamp, and release notes (the first line of the notes is used as the title).
- The **top** of a stack is the most recently published pancake that has not been withdrawn. Clients detect updates by checking whether the stack's top version differs from their installed version, so withdrawing a broken release automatically rolls clients back to the previous one.

Stack names and versions must be 1 to 64 characters long, using ASCII letters, digits, `.`, `_`, `-`, and `+`, and starting with a letter or digit. Comparisons are case-insensitive. Crumb treats versions as opaque labels and orders releases by publish order rather than parsing version numbers.

A pancake can tag any submitted changelist as long as the stack's stream has at least one submission by that point. Publishing without specifying `-Change` tags the server's latest changelist.

Re-publishing the same version at the same changelist is idempotent: it returns the existing pancake and updates its notes if new notes are provided. Publishing the same version at a different changelist is rejected so a version tag never changes what it points to.

## Permissions

All permission checks run against the entire stream belonging to the stack:

- Creating a stack, publishing, and withdrawing require `Write`.
- Reading and listing require `Read`. Without `Read`, the stack is omitted from lists and reported as missing.
- Because stack names are globally unique, creating a stack with an already-taken name is rejected even if the caller does not have `Read` access to the existing stack.

Installing a pancake runs its build recipe locally under the installing user's account. Giving someone `Write` access to a stack's stream—or to any stream listed in its `Needs`—effectively allows them to run arbitrary code on every machine that updates from that stack.

## The recipe

Build instructions live in `Pancake.cdf` at the root of the stack's stream. Because it is a normal versioned file, every pancake is built using the recipe from its own changelist.

```
Pancake {
	Needs = {
		glue = "//glue/Main"
		pine = "//pine/Main@1180"
	}
	Build = {
		Steps = [
			"cmake --preset linux-shipping"
			"cmake --build --preset linux-shipping"
			"cmake --install build/linux --prefix Out"
		]
		Output = "Out"
		Run = "beans"
	}
	Windows = {
		Steps = ["powershell -ExecutionPolicy Bypass -File Scripts/Pack.ps1 -Version {Version}"]
		Output = "Out"
		Run = "beans.exe"
	}
}
```

| Field | Meaning |
| --- | --- |
| `Needs` | Additional streams to fetch alongside the main sources, mapped to sibling folder names. Fetched at the pancake's changelist unless a specific changelist is given with `@`. |
| `Build` | Default build configuration for all platforms. Platform blocks (`Windows`, `Linux`, `MacOS`) replace `Build` entirely on that OS. |
| `Steps` | Commands executed in order from the root of the main source folder. The first non-zero exit code aborts the build. |
| `Output` | Path inside the main source folder containing the finished build output. |
| `Run` | Optional executable inside `Output` to launch after installation. |

Commands in `Steps` are executed directly without a shell. If a step requires a shell, invoke it explicitly (for example, `cmd /c .\\Pack.cmd`, with backslashes escaped as usual in CDF). The placeholders `{Stack}`, `{Version}`, `{Number}`, and `{Change}` are expanded before running each step. Previous files in `Output` are preserved across builds, so a recipe that requires a clean output directory should clear it itself.

## Building

Each stack builds in its own work directory, defaulting to `Crumb/Pancakes/<stack>` inside the user's cache directory. You can override this with `-Work` or the `CRUMB_PANCAKE_FOLDER` environment variable (useful on Windows to avoid path length limits). If the target directory already contains unrelated files, the build refuses to use it.

| Path | Purpose |
| --- | --- |
| `Sources/<depot>` | Main stream synced to the pancake's changelist. |
| `Sources/<need>` | Each additional stream listed in `Needs`. |
| `Output` | The last successful build, along with its `.pancake` manifest. |
| `Build.log` | Combined output from the last build's steps. |
| `Build.lock` | Lock file held while a build or install is using the directory. |

Each folder under `Sources/` is an unregistered local workspace kept between builds, allowing incremental syncs and incremental builds. Any tracked source files modified during a previous build are restored before syncing, while untracked build artifacts are left in place.

A failed build leaves `Output` untouched. If the requested pancake is already built in `Output`, it is reused unless `-Rebuild` is specified.

## Installing

Every installed pancake directory contains a `.pancake` metadata file recording the server, stack, version, number, changelist, executable (`Run`), and the full list of files installed by the build. `check` and `update` read this file to determine what is currently installed.

Installation swaps directories atomically:

1. Verify that the target directory does not exist, is empty, or holds an earlier installation from the same stack. Anything else is rejected untouched.
2. Copy the build output into a sibling staging folder, `<folder>.pancake-new`.
3. Rename `<folder>` to `<folder>.pancake-old` and rename `<folder>.pancake-new` to `<folder>`. If the second rename fails, revert the first.
4. Move any user-created files, links, and empty folders from `<folder>.pancake-old` into `<folder>`. If a user file has the same name as a file in the new build, keep the user's copy with a `.old` suffix. Symlinks and junctions are moved as links without touching their targets.
5. Delete the files listed in the old `.pancake` manifest, then remove `<folder>.pancake-old`. If unexpected files remain, leave them in place and report them.

If an earlier install was interrupted between renames, the next install detects and recovers from it.

Installing into a symlink or junction is refused so the swap does not replace the link itself.

If files in the install directory are currently in use (for example, while the application is running), the install does not modify the directory. `-Wait <seconds>` retries for up to the given duration before failing cleanly. On Windows, a `crumb` executable stored inside the target directory cannot update that directory because it locks the folder itself.

## Self-updating apps

1. Run `crumb pancake check -In <app-folder> -Json` and read the resulting JSON line. `state` is either `update` or `current`, accompanied by `version`, `notes`, and `installed` for display.
2. After the user confirms, launch `crumb pancake update -In <app-folder> -Wait 60 -Start` as a detached process and exit the app.
3. `crumb` builds the new release, waits for the app to exit, swaps the folder, and starts the new executable. If the update fails after the app has exited, `crumb` restarts the previous version.

To avoid blocking the user during a long build, run `crumb pancake build <stack>` while the app is still open, then run `update` afterward to pick up the cached build.

Applications linking `Crumb.Client` can also call `CheckForPancakeUpdate`, `BuildPancake`, and `InstallPancake` directly. On Windows, the install swap still needs to run from a process outside the target directory.

## Limitations

- Every machine that updates must have the toolchain required by the recipe installed locally.
- `KeepHead` and `obliterate` remove historical file content; any pancake referencing purged revisions can no longer be fetched.
- On Unix platforms, running binaries can be replaced on disk and in-use detection is not always reliable, so `-Wait` may not detect a still-exiting process and the new version can start before the old one finishes shutting down.
- Pancakes are not cryptographically signed; trust relies on the connection to the server and on who holds `Write` permission to the relevant streams.
