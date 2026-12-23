// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/StreamMessages.hpp>

namespace CR {

class Connection;
class Workspace;

struct CreateStreamOptions
{
	String Root;
	String ParentRoot;
	ChangeId AtChange = kHeadChange;
	String Description;
};

struct CreateStreamClientResult
{
	StreamRecord Stream;
	ChangeId Change = {};
	uint64 FileCount = 0;
};

ClientResult<CreateStreamClientResult> CreateStream(Connection& connection, const CreateStreamOptions& options);

ClientResult<Array<StreamRecord>> ListStreams(
	Connection& connection,
	StringView depot_name = {},
	bool include_closed = false);

ClientResult<StreamRecord> CloseStream(Connection& connection, StringView root);

ClientResult<SyncFilesResult> SwitchStream(
	Workspace& workspace,
	Connection& connection,
	StringView target_stream,
	const TransferOptions& transfer = {},
	bool allow_mass_delete = true);

struct StreamMergeEntry
{
	String StreamPath;
	String Action;
	ChangeId SourceChange = {};
	ChangeId TargetChange = {};
	String Detail;
	bool bConflict = false;
	bool bOpened = false;
};

struct StreamMergeOptions
{
	String SourceStream;
	ChangeId AtChange = kHeadChange;
	PendingChangeId TargetChange = kDefaultPendingChange;
	bool bPreview = false;
	TransferOptions Transfer;
};

struct StreamMergeResult
{
	String SourceStream;
	ChangeId SourceChange = {};
	bool bPreview = false;
	Array<StreamMergeEntry> Entries;
};

ClientResult<StreamMergeResult> MergeStream(
	Workspace& workspace,
	Connection& connection,
	const StreamMergeOptions& options);

} // namespace CR
