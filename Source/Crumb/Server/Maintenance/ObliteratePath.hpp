// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

class Depot;

struct ObliterateOptions
{
	String Path;
	String Stream;
	bool bPreview = false;
};

struct ObliteratedFile
{
	FileId File = {};
	String DepotPath;
	uint64 NumRevisions = 0;
};

struct ObliterateResult
{
	bool bPreview = false;
	String Pattern;
	Array<ObliteratedFile> Files;
	uint64 NumRevisions = 0;
	uint64 NumChangesRemoved = 0;
	uint64 NumOpenedRemoved = 0;
	uint64 NumLocksRemoved = 0;
	uint64 NumShelvedRemoved = 0;
	uint64 NumPlansRemoved = 0;
	uint64 NumIntegrationsRemoved = 0;
};

Result<ObliterateResult> ObliterateServerPath(Depot& depot, const ObliterateOptions& options);

Result<ObliterateResult> ObliterateServerPath(StringView root, const ObliterateOptions& options);

} // namespace CR
