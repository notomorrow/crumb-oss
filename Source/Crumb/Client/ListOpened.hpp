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
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class Workspace;






struct ListOpenedOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	bool bAllWorkspaces = false;
	Optional<PendingChangeId> Change;
};



ClientResult<Array<OpenedRecord>> ListOpenedFiles(Workspace& workspace, Connection& connection, const ListOpenedOptions& options);



ClientResult<> RefreshOpenedCopy(Workspace& workspace, Connection& connection);

} // namespace CR
