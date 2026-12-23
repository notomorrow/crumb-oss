// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>

namespace CR {

class ChunkCache;
class Connection;
class Workspace;

struct RevertedFile
{
	String StreamPath;
	EFileAction Action = EFileAction::Add;
	bool bFetched = false;
};

struct RevertOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	bool bOnlyUnchanged = false;
	bool bKeepLocal = false;
	bool bDeleteAdded = false;
	Optional<PendingChangeId> Change;
	ChunkCache* pCache = nullptr;
	TransferOptions Transfer;
};

struct RevertFilesResult
{
	Array<RevertedFile> Reverted;
	Array<SkippedFile> Skipped;
};

ClientResult<RevertFilesResult> RevertFiles(Workspace& workspace, Connection& connection, const RevertOptions& options);

ClientResult<Array<RevertedFile>> RevertFiles(
	Workspace& workspace,
	Connection& connection,
	Span<const String> paths,
	StringView current_folder);

ClientResult<Array<String>> ResolvePathPatterns(Workspace& workspace, Span<const String> paths, StringView current_folder);

} // namespace CR
