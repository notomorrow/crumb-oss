// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/OpeningSupport.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class Workspace;

struct DeleteOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	PendingChangeId Change = kDefaultPendingChange;
};

ClientResult<OpeningResult> DeleteFiles(Workspace& workspace, Connection& connection, const DeleteOptions& options);

} // namespace CR
