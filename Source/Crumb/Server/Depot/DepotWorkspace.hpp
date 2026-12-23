// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

struct DepotWorkspaceSettings
{
	String Name;
	String Host;
	String Root;
	StreamId Stream = {};
	Array<String> View;
};

struct DepotWorkspace
{
	WorkspaceId Id = {};
	UserId Owner = {};
	String OwnerName;
	String StreamRoot;
	DepotWorkspaceSettings Settings;
	uint64 CreatedTime = 0;
	uint64 UpdatedTime = 0;
};

} // namespace CR
