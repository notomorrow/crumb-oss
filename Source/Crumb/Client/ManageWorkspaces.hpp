// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

namespace CR {

class Connection;
class Workspace;

ClientResult<Array<WorkspaceRecord>> ListWorkspaces(Connection& connection, StringView owner_name, StringView stream);

struct UpdateWorkspaceOptions
{
	Optional<Array<String>> View;
	Optional<ELineEndings> LineEndings;
	Optional<String> Stream;
	Optional<String> Host;
};

ClientResult<WorkspaceRecord> UpdateWorkspace(
	Workspace& workspace,
	Connection& connection,
	const UpdateWorkspaceOptions& options);

struct DeleteWorkspaceResult
{
	bool bDeleted = false;
	uint32 RevertedCount = 0;
};

ClientResult<DeleteWorkspaceResult> DeleteWorkspace(Connection& connection, StringView name, bool force);

} // namespace CR
