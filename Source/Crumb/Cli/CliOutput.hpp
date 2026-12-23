// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/CreateWorkspace.hpp>
#include <Crumb/Client/FileLocks.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/OpeningSupport.hpp>
#include <Crumb/Client/ReconcileFiles.hpp>
#include <Crumb/Client/ResolveFiles.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/Workspace/ScanWorkspace.hpp>

namespace CR::Cli {

struct OutputLine
{
	String State;
	String Path;
	String Detail;
};

String FormatOutputLine(const OutputLine& line);

String FormatOutputLineJson(const OutputLine& line);

String FormatOutputLines(Span<const OutputLine> lines, bool json);

String FormatByteSize(uint64 bytes);

String FormatUtcTime(uint64 seconds);

StringView FirstLine(StringView text);

StringView GetSyncActionWord(ESyncAction action);

StringView GetFileStateWord(EWorkspaceFileState state);

Array<OutputLine> DescribeAddResult(const AddFilesResult& result);
Array<OutputLine> DescribeRevertResult(Span<const RevertedFile> files);
Array<OutputLine> DescribeSubmitResult(const SubmitChangeResult& result);
Array<OutputLine> DescribeSyncResult(const SyncFilesResult& result);
Array<OutputLine> DescribeStatus(const WorkspaceScan& scan);
Array<OutputLine> DescribeLog(Span<const ChangeRecord> changes);
Array<OutputLine> DescribeChangeLines(const ChangeDescription& description);
Array<OutputLine> DescribeCreatedWorkspace(const CreateWorkspaceResult& result);

String DescribeRefusal(const OpenedRecord& record, bool offer_sync = false);

String DescribeOpenedDetail(const OpenedRecord& record);

Array<OutputLine> DescribeOpeningResult(const OpeningResult& result);
Array<OutputLine> DescribeCheckoutResult(const CheckoutResult& result);
Array<OutputLine> DescribeMoveResult(const MoveResult& result);
Array<OutputLine> DescribeRevertFilesResult(const RevertFilesResult& result);
Array<OutputLine> DescribeLockResult(const LockFilesResult& result);
Array<OutputLine> DescribeUnlockResult(const UnlockFilesResult& result);
Array<OutputLine> DescribeReconcileResult(const ReconcileResult& result);

Array<OutputLine> DescribeOpenedList(Span<const OpenedRecord> records, bool all_workspaces);

Array<OutputLine> DescribePendingChanges(Span<const PendingChangeRecord> changes, uint32 default_opened_count);

Array<OutputLine> DescribeWorkspaceStatus(const WorkspaceScan& scan);

StringView GetOpenedSyncWord(EOpenedSyncOutcome outcome);

StringView GetResolveOutcomeWord(EResolveOutcome outcome);

Array<OutputLine> DescribeResolveResult(const ResolveFilesResult& result);

String FormatAge(uint64 age_seconds);

Array<OutputLine> DescribeShelveResult(const ShelveResult& result);
Array<OutputLine> DescribeDeleteShelfResult(PendingChangeId change, const DeleteShelfResult& result);
Array<OutputLine> DescribeUnshelveResult(const UnshelveResult& result);
Array<OutputLine> DescribeShelves(Span<const ShelfRecord> shelves, uint64 now_seconds);
Array<OutputLine> DescribeShelfLines(const ShelfDescription& description);
Array<OutputLine> DescribeSubmitShelfResult(const SubmitShelfClientResult& result);

} // namespace CR::Cli
