// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class Workspace;

struct LockFilesResult
{
	Array<OpenedRecord> Locked;
	Array<OpenedRecord> Refused;
};

ClientResult<LockFilesResult> LockFiles(Workspace& workspace, Connection& connection, Span<const String> paths, StringView current_folder);

struct UnlockFilesResult
{
	Array<OpenedRecord> Unlocked;
	Array<OpenedRecord> Broken;
};

ClientResult<UnlockFilesResult> UnlockFiles(
	Workspace& workspace,
	Connection& connection,
	Span<const String> paths,
	StringView current_folder,
	bool force);

} // namespace CR
