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
#include <Crumb/Client/OpeningSupport.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class ChunkCache;
class Connection;
class Workspace;

struct CheckoutOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	PendingChangeId Change = kDefaultPendingChange;
	bool bSyncFirst = false;
	ChunkCache* pCache = nullptr;
	TransferOptions Transfer;
};

struct CheckoutResult
{
	Array<OpenedRecord> Opened;
	Array<OpenedRecord> Refused;
	Array<SkippedFile> Skipped;
	Array<String> Synced;
};

ClientResult<CheckoutResult> CheckoutFiles(Workspace& workspace, Connection& connection, const CheckoutOptions& options);

} // namespace CR
