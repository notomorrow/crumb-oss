// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

namespace CR {

class Connection;

struct CreateWorkspaceOptions
{
	String Name;
	String Stream;
	String Root;
	Array<String> View;
	String Host;
	ELineEndings LineEndings = ELineEndings::Native;
};

struct CreateWorkspaceResult
{
	WorkspaceRecord Record;
	bool bCreatedOnServer = false;
	String Root;
};

ClientResult<CreateWorkspaceResult> CreateWorkspace(Connection& connection, const CreateWorkspaceOptions& options);

} // namespace CR
