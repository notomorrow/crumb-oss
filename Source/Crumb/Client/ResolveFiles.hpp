// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/ResolveType.hpp>

namespace CR {

class ChunkCache;
class Connection;
class TaskSystem;
class Workspace;

enum class EResolveMode : uint8
{
	Auto,
	Theirs,
	Yours,
	Markers,
	Tool,
};

enum class EResolveMethod : uint8
{
	Merge,
	MergeWithMarkers,
	TakeTheirs,
	KeepYours,
	RunTool,
	NeedsChoice,
};

EResolveMethod SelectResolveMethod(const FileType& type, EFileAction action, EResolveMode mode);

EResolveType GetResolveType(EResolveMethod method, size_t conflicts);

struct ResolveOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	EResolveMode Mode = EResolveMode::Auto;
	StringView MergeTool;
	ChunkCache* pCache = nullptr;
	TaskSystem* pTasks = nullptr;
};

enum class EResolveOutcome : uint8
{
	Resolved,
	Conflicts,
	NeedsChoice,
	TheirsDeleted,
	AddedByOther,
	ToolFailed,
};

struct ResolvedFile
{
	String StreamPath;
	String LocalStreamPath;
	EResolveOutcome Outcome = EResolveOutcome::Resolved;
	EResolveType How = EResolveType::None;
	ChangeId BaseChange = {};
	ChangeId TheirsChange = {};
	size_t ConflictCount = 0;
	String Detail;
};

struct ResolveFilesResult
{
	Array<ResolvedFile> Files;
};

ClientResult<ResolveFilesResult> ResolveFiles(Workspace& workspace, Connection& connection, const ResolveOptions& options);

Result<Array<String>> ExpandMergeToolCommand(StringView command, StringView base, StringView theirs, StringView yours, StringView out);

} // namespace CR
