// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Server/Depot/DepotRevision.hpp>

namespace CR {

struct DepotChange
{
	ChangeId Id = {};
	StreamId Stream = {};
	String StreamRoot;
	UserId User = {};
	String UserName;
	WorkspaceId Workspace = {};
	String WorkspaceName;
	uint64 Time = 0;
	String Description;
	uint64 NumFiles = 0;
};

struct DepotLogEntry
{
	DepotRevision Revision;
	DepotChange Change;
};

} // namespace CR
