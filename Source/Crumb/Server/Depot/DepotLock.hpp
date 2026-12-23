// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

struct DepotLockHolder
{
	String Path;
	WorkspaceId Workspace = {};
	String WorkspaceName;
	UserId User = {};
	String UserName;
	uint64 Since = 0;
};

} // namespace CR
