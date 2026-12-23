// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

struct DepotPendingChange
{
	PendingChangeId Id = {};

	WorkspaceId Workspace = {};
	String WorkspaceName;

	UserId User = {};

	String UserName;
	String Description;

	uint64 CreatedTime = 0;
	uint64 NumFiles = 0;
};

struct DepotCreatedPendingChange
{
	DepotPendingChange Change;
	bool bCreated = false;
};

} // namespace CR
