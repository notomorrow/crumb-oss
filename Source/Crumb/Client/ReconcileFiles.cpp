// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/ReconcileFiles.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/OpeningSupport.hpp>
#include <Crumb/Client/Workspace/DetectFileType.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>

namespace CR {

namespace {

Array<OpenFileEntry> MakeEntries(Span<const ReconcileEntry> planned, EFileAction action)
{
	Array<OpenFileEntry> entries;

	for (const ReconcileEntry& file : planned)
	{
		if (file.Action == action)
		{
			OpenFileEntry& entry = entries.EmplaceBack();
			entry.StreamPath = file.StreamPath;
			entry.BaseChange = file.BaseChange;
			entry.Type = file.Type;
		}
	}

	return entries;
}


const WorkspaceFileStatus* FindPartner(const WorkspaceScan& scan, const HashMap<String, size_t>& paired_files, const WorkspaceFileStatus& file)
{
	const bool missing = file.State == EWorkspaceFileState::Missing;
	const String& other = missing ? file.MoveTarget : file.MoveSource;

	if (other.IsEmpty() || (!missing && file.State != EWorkspaceFileState::Untracked))
	{
		return nullptr;
	}

	const auto found = paired_files.Find(other);

	if (found == paired_files.end())
	{
		return nullptr;
	}

	const WorkspaceFileStatus& partner = scan.Files[found->Value];
	const bool matches = missing ? partner.State == EWorkspaceFileState::Untracked && partner.MoveSource == file.StreamPath
	                             : partner.State == EWorkspaceFileState::Missing && partner.MoveTarget == file.StreamPath && partner.Have.HasValue();

	return matches ? &partner : nullptr;
}

Array<MoveFileEntry> MakeMoveEntries(Span<const ReconcileEntry> planned)
{
	Array<MoveFileEntry> moves;

	for (const ReconcileEntry& file : planned)
	{
		if (file.Action == EFileAction::MoveAdd)
		{
			MoveFileEntry& move = moves.EmplaceBack();
			move.SourcePath = file.MoveSource;
			move.SourceBaseChange = file.BaseChange;
			move.TargetPath = file.StreamPath;
			move.Type = file.Type;
		}
	}

	return moves;
}

} // namespace

Array<ReconcileEntry> PlanReconcile(const WorkspaceScan& scan, Array<SkippedFile>& out_skipped)
{
	HashMap<String, size_t> paired_files;

	for (size_t index = 0; index < scan.Files.Size(); ++index)
	{
		const WorkspaceFileStatus& file = scan.Files[index];

		if (!file.MoveSource.IsEmpty() || !file.MoveTarget.IsEmpty())
		{
			paired_files.Insert(file.StreamPath, index);
		}
	}

	Array<ReconcileEntry> planned;

	for (const WorkspaceFileStatus& file : scan.Files)
	{
		const WorkspaceFileStatus* partner = FindPartner(scan, paired_files, file);
		ReconcileEntry entry;
		entry.StreamPath = file.StreamPath;
		entry.LocalPath = file.LocalPath;

		switch (file.State)
		{
		case EWorkspaceFileState::Hijacked:
			entry.Action = EFileAction::Edit;
			break;
		case EWorkspaceFileState::Missing:
			if (partner != nullptr)
			{
				entry.Action = EFileAction::MoveDelete;
				entry.MoveTarget = partner->StreamPath;
				break;
			}

			entry.Action = EFileAction::Delete;
			break;
		case EWorkspaceFileState::Untracked:
			if (file.bBadName)
			{
				out_skipped.PushBack(SkippedFile{file.StreamPath, String("the depot refuses this name, so it can't be added")});
				continue;
			}

			if (partner != nullptr)
			{
				entry.Action = EFileAction::MoveAdd;
				entry.MoveSource = partner->StreamPath;
				entry.BaseChange = partner->Have->Change;
				entry.Type = partner->Have->Type;
				planned.PushBack(std::move(entry));
				continue;
			}

			entry.Action = EFileAction::Add;
			break;
		default:
			continue;
		}

		if (file.Have.HasValue())
		{
			entry.BaseChange = file.Have->Change;
			entry.Type = file.Have->Type;
		}

		planned.PushBack(std::move(entry));
	}

	return planned;
}

ClientResult<ReconcileResult> ReconcileFiles(Workspace& workspace, Connection& connection, const ReconcileOptions& options)
{
	StatusOptions status;
	status.Paths = options.Paths;
	status.CurrentFolder = options.CurrentFolder;
	status.pTasks = options.pTasks;
	CR_TRY_ASSIGN(const WorkspaceScan scan, GetStatus(workspace, &connection, status));

	ReconcileResult result;
	result.bPreview = options.bPreview;
	Array<ReconcileEntry> planned = PlanReconcile(scan, result.Skipped);

	for (ReconcileEntry& entry : planned)
	{
		if (entry.Action == EFileAction::Add)
		{
			Result<EFileTypeBase> base = DetectFileTypeBase(JoinPath(workspace.GetRoot(), entry.LocalPath.View()).View());

			if (!base)
			{
				result.Skipped.PushBack(SkippedFile{entry.StreamPath, String(base.error().Message())});
				continue;
			}

			entry.Type = FileType::Default(*base);
		}

		result.Planned.PushBack(std::move(entry));
	}

	if (options.bPreview)
	{
		return result;
	}

	const Span<const ReconcileEntry> plan(result.Planned.Data(), result.Planned.Size());
	OpeningResult opening;
	const Array<OpenFileEntry> edits = MakeEntries(plan, EFileAction::Edit);
	CR_TRY(OpenFilesInBatches(
		workspace,
		connection,
		options.Change,
		EFileAction::Edit,
		Span<const OpenFileEntry>(edits.Data(), edits.Size()),
		[&](const OpenedRecord& record, HaveListBatch&) -> Result<> {
			return MakeWritable(workspace, record.StreamPath.View());
		},
		opening));

	const Array<MoveFileEntry> moves = MakeMoveEntries(plan);
	MoveResult moved;
	CR_TRY(OpenMoves(workspace, connection, options.Change, Span<const MoveFileEntry>(moves.Data(), moves.Size()), true, moved));

	for (MovedFileRecord& record : moved.Moved)
	{
		if (record.bSourceOpened)
		{
			opening.Opened.PushBack(std::move(record.Source));
		}

		opening.Opened.PushBack(std::move(record.Target));
	}

	for (OpenedRecord& record : moved.Refused)
	{
		opening.Refused.PushBack(std::move(record));
	}

	const Array<OpenFileEntry> deletes = MakeEntries(plan, EFileAction::Delete);
	CR_TRY(OpenFilesInBatches(
		workspace,
		connection,
		options.Change,
		EFileAction::Delete,
		Span<const OpenFileEntry>(deletes.Data(), deletes.Size()),
		[](const OpenedRecord&, HaveListBatch&) -> Result<> { return {}; },
		opening));

	const Array<OpenFileEntry> adds = MakeEntries(plan, EFileAction::Add);
	CR_TRY(OpenFilesInBatches(
		workspace,
		connection,
		options.Change,
		EFileAction::Add,
		Span<const OpenFileEntry>(adds.Data(), adds.Size()),
		[](const OpenedRecord&, HaveListBatch&) -> Result<> { return {}; },
		opening));

	result.Opened = std::move(opening.Opened);
	result.Refused = std::move(opening.Refused);

	return result;
}

} // namespace CR
