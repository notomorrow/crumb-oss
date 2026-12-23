// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/Workspace/ScanWorkspace.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

class TaskSystem;
class Workspace;

struct MoveCandidateHash
{
	size_t FileIndex = 0;
	FileType Type;
	ContentHash Id;
	bool bHashed = false;
};

Array<MoveCandidateHash> ListMoveCandidateHashes(const WorkspaceScan& scan);

void PairMovedFiles(WorkspaceScan& scan, Span<const MoveCandidateHash> hashes);

void FindMovedFiles(const Workspace& workspace, WorkspaceScan& scan, TaskSystem* tasks);

} // namespace CR
