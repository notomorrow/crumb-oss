// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class ChunkCache;
class Connection;
class Workspace;

struct PrintedFile
{
	String Stream;
	FileRecord File;
	DownloadStats Download;
};

ClientResult<PrintedFile> PrintFile(
	Workspace* workspace,
	Connection& connection,
	StringView spec,
	StringView current_folder,
	ChunkCache* cache,
	ContentSink sink);

} // namespace CR
