// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class ChunkCache;
class Connection;
class Workspace;

struct SyncArguments
{
	Array<String> Paths;
	Optional<ChangeId> Target;
	Optional<uint32> TargetRevision;
	bool bNone = false;
};

Result<SyncArguments> ParseSyncArguments(Span<const String> arguments);

struct SyncOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	Optional<ChangeId> Target;
	Optional<uint32> TargetRevision;
	bool bNone = false;
	bool bForce = false;
	bool bKeepLocal = false;
	bool bAllowMassDelete = false;
	bool bPreview = false;
	TransferOptions Transfer;
	Function<Result<>(size_t placed, size_t total)> OnFilePlaced;
};

enum class ESyncAction : uint8
{
	Add,
	Update,
	Delete,
	Refresh,
	SkipOpened,
	Blocked,
	Unchanged,
};

enum class ELocalFileState : uint8
{
	Missing,
	SameAsHave,
	DiffersFromHave,
	UntrackedSameAsTarget,
	Untracked,
};

struct SyncCandidate
{
	String StreamPath;
	Optional<FileRecord> Target;
	Optional<HaveRow> Have;
	bool bOpened = false;
	ELocalFileState Local = ELocalFileState::Missing;
};

ESyncAction PlanSyncFile(const SyncCandidate& candidate, bool force);

bool IsMassDelete(size_t deletes, uint64 have_count);

enum class EOpenedSyncOutcome : uint8
{
	Untouched,
	MovesHave,
	NeedsResolve,
	DeletedAtTarget,
	AddedAtTarget,
};

bool IsOpenedOnOwnBase(const OpenedRow& opened);

struct OpenedSyncCandidate
{
	OpenedRow Opened;

	Optional<FileRecord> Target;
	Optional<HaveRow> Have;
};

EOpenedSyncOutcome PlanOpenedSyncFile(const OpenedSyncCandidate& candidate);

struct SyncFileAction
{
	String StreamPath;
	ESyncAction Action = ESyncAction::Unchanged;
	Optional<FileRecord> Target;
	String Reason;
	EOpenedSyncOutcome Opened = EOpenedSyncOutcome::Untouched;
};

struct SyncFilesResult
{
	ChangeId Target = {};
	Array<SyncFileAction> Files;
	bool bPreview = false;
	bool bMovedBaseChange = false;
	DownloadStats Download;
	Array<String> Scheduled;
	String ScheduleError;
};

ClientResult<SyncFilesResult> SyncFiles(
	Workspace& workspace,
	Connection& connection,
	ChunkCache* cache,
	const SyncOptions& options);

} // namespace CR
