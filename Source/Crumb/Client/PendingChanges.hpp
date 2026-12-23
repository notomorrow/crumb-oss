// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/OpeningSupport.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class Workspace;

Result<PendingChangeId> ParsePendingChangeId(StringView text);

String FormatPendingChangeId(PendingChangeId change);

ClientResult<PendingChangeRecord> CreatePendingChange(Connection& connection, StringView description);

ClientResult<PendingChangeRecord> UpdatePendingChange(Connection& connection, PendingChangeId change, StringView description);

ClientResult<bool> DeletePendingChange(Connection& connection, PendingChangeId change);

ClientResult<Array<PendingChangeRecord>> ListPendingChanges(Connection& connection, bool all_workspaces = false);

struct ReopenOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	Optional<PendingChangeId> Change;
	Optional<FileType> Type;
};

ClientResult<OpeningResult> ReopenFiles(Workspace& workspace, Connection& connection, const ReopenOptions& options);

} // namespace CR
