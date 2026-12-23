// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Function.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>

namespace CR {

class Connection;
class Workspace;

enum class ESubmitStage : uint8
{
	Chunked,
	Begun,
	Uploaded,
	Committed,
};

struct SubmitChangeResult;

struct SubmitOptions
{
	String Description;
	TransferOptions Transfer;
	Function<ClientResult<>(ESubmitStage stage, const SubmitChangeResult& progress)> OnStage;
	PendingChangeId Change = kDefaultPendingChange;
	bool bKeepUnchanged = false;
};

struct SubmittedFile
{
	String StreamPath;
	EFileAction Action = EFileAction::Add;
	FileType Type;
	ContentHash ContentId;
	uint64 Size = 0;
};

struct SubmitChangeResult
{
	ChangeId Change = {};
	Array<SubmittedFile> Files;
	UUID SubmitKey = UUID::Invalid();
	bool bResumed = false;
	bool bAlreadyCommitted = false;
	uint64 MissingChunks = 0;
	UploadStats Upload;
	PendingChangeId PendingChange = kDefaultPendingChange;
	Array<String> Unchanged;
};

inline constexpr StringView kSubmitKeyFileName = "Submit.key";

inline constexpr StringView kSubmitKeyTextKey = "SubmitKey";

struct KeptSubmit
{
	UUID Key = UUID::Invalid();
	PendingChangeId Change = kDefaultPendingChange;
};

Result<Optional<KeptSubmit>> LoadKeptSubmit(Workspace& workspace);

Result<Optional<UUID>> LoadSubmitKey(Workspace& workspace);

enum class ESubmitFilePlan : uint8
{
	Send,
	DropUnchanged,
};

struct SubmitCandidate
{
	OpenedRow Opened;
	Optional<HaveRow> Have;
	Optional<ContentHash> LocalId;
};

ESubmitFilePlan PlanSubmitFile(const SubmitCandidate& candidate, bool keep_unchanged);

SubmitFileRecord MakeSubmitFileRecord(const OpenedRow& opened);

RemoteError ExplainSubmitRefusal(const RemoteError& error);

ClientResult<SubmitChangeResult> SubmitChange(Workspace& workspace, Connection& connection, const SubmitOptions& options);

} // namespace CR
