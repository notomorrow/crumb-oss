// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Workspace/ScanWorkspace.hpp>

namespace CR {

class Connection;
class TaskSystem;
class Workspace;

struct StatusOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;

	bool bVerify = false;
	bool bIncludeUnchanged = false;
	bool bFindMoves = true;

	TaskSystem* pTasks = nullptr;
};

ClientResult<WorkspaceScan> GetStatus(Workspace& workspace, Connection* connection, const StatusOptions& options);

} // namespace CR
