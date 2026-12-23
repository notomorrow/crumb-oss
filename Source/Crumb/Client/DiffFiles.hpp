// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>

namespace CR {

class ChunkCache;
class Connection;
class TaskSystem;
class Workspace;

using DiffSink = FunctionRef<Result<>(StringView text)>;

struct DiffOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	StringView Against;
	size_t ContextLines = 3;
	ChunkCache* pCache = nullptr;
	TaskSystem* pTasks = nullptr;
};

struct DiffedFile
{
	String StreamPath;
	String BaseLabel;
	String OtherLabel;
	bool bBinary = false;
	bool bDiffers = false;
	uint64 BaseSize = 0;
	uint64 OtherSize = 0;
	ContentHash BaseId;
	ContentHash OtherId;
};

struct DiffFilesResult
{
	Array<DiffedFile> Files;
};

ClientResult<DiffFilesResult> DiffFiles(Workspace& workspace, Connection& connection, const DiffOptions& options, DiffSink sink);

} // namespace CR
