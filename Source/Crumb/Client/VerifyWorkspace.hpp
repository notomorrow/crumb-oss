// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/ClientResult.hpp>

namespace CR {

class TaskSystem;
class Workspace;

struct VerifyIssue
{
	String StreamPath;
	String Issue;
	String Detail;
};

struct VerifyWorkspaceResult
{
	uint64 Checked = 0;
	Array<VerifyIssue> Issues;
};

ClientResult<VerifyWorkspaceResult> VerifyWorkspace(
	Workspace& workspace,
	Span<const String> paths = {},
	StringView current_folder = {},
	TaskSystem* tasks = nullptr);

} // namespace CR
