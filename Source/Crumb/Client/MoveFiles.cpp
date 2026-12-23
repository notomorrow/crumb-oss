// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/MoveFiles.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/OpeningSupport.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr StringView kFolderSuffix = "/...";

Optional<String> FolderOfPattern(StringView pattern)
{
	if (pattern == "...")
	{
		return String();
	}

	if (pattern.EndsWith(kFolderSuffix))
	{
		const StringView folder = pattern.Substring(0, pattern.Size() - kFolderSuffix.Size());

		if (folder.Find('*') == kInvalidIndex && !folder.Contains("..."))
		{
			return String(folder);
		}
	}

	return {};
}

String JoinStreamPath(StringView folder, StringView rest)
{
	return folder.IsEmpty() ? String(rest) : Format("{}/{}", folder, rest);
}

MoveFileEntry MakeMoveEntry(const MatchedFile& file, StringView target, const MoveOptions& options)
{
	MoveFileEntry entry;
	entry.SourcePath = file.StreamPath;
	entry.SourceBaseChange = file.Have.HasValue() ? file.Have->Change : ChangeId(0);
	entry.TargetPath = target;

	if (options.Type.HasValue())
	{
		entry.Type = *options.Type;
		entry.bTypeFromUser = true;
	}
	else if (file.Opened.HasValue())
	{
		entry.Type = file.Opened->Type;
	}
	else if (file.Have.HasValue())
	{
		entry.Type = file.Have->Type;
	}

	return entry;
}

Optional<String> WhyNotMovable(const MatchedFile& file, PendingChangeId change)
{
	if (!file.Opened.HasValue())
	{
		return {};
	}

	if (IsRemovingAction(file.Opened->Action))
	{
		return Format("opened for {}; revert it first", file.Opened->Action);
	}

	if (file.Opened->PendingChange != change)
	{
		return Format("opened in {}; move it with change move", file.Opened->PendingChange);
	}

	return {};
}

} // namespace

ClientResult<MovePlan> PlanMoveFiles(Workspace& workspace, const MoveOptions& options)
{
	if (options.Source.IsEmpty() || options.Target.IsEmpty())
	{
		return RemoteError(Error(String("Name a file to move and where to: crumb move <from> <to>")));
	}

	CR_TRY_ASSIGN(const String source_pattern, workspace.ResolveStreamPattern(options.Source, options.CurrentFolder));
	CR_TRY_ASSIGN(const String target_pattern, workspace.ResolveStreamPattern(options.Target, options.CurrentFolder));
	MovePlan plan;
	const Optional<String> source_folder = FolderOfPattern(source_pattern.View());

	if (source_folder.HasValue())
	{
		const Optional<String> target_folder = FolderOfPattern(target_pattern.View());

		if (!target_folder.HasValue())
		{
			return RemoteError(CR_MAKE_ERROR("Moving the folder {} needs a target folder ending in /..., such as {}/...", options.Source, options.Target));
		}

		if (FoldPathCase(source_folder->View()) == FoldPathCase(target_folder->View()) && *source_folder == *target_folder)
		{
			return RemoteError(CR_MAKE_ERROR("{} and {} are the same folder", options.Source, options.Target));
		}

		const String argument[] = {source_pattern};
		Array<SkippedFile> unmatched;
		CR_TRY_ASSIGN(const Array<MatchedFile> files, MatchWorkspaceFiles(workspace, Span<const String>(argument, 1), StringView(), true, unmatched));

		if (files.IsEmpty())
		{
			return RemoteError(CR_MAKE_ERROR("No file of the workspace is under {}", options.Source));
		}

		const size_t prefix = source_folder->IsEmpty() ? 0 : source_folder->Size() + 1;
		HashSet<String> moving_sources;

		for (const MatchedFile& file : files)
		{
			if (!WhyNotMovable(file, options.Change).HasValue())
			{
				moving_sources.Insert(FoldPathCase(file.StreamPath.View()));
			}
		}

		for (const MatchedFile& file : files)
		{
			if (const Optional<String> reason = WhyNotMovable(file, options.Change))
			{
				plan.Skipped.PushBack(SkippedFile{file.StreamPath, *reason});
				continue;
			}

			const String target = JoinStreamPath(target_folder->View(), file.StreamPath.View().Substring(prefix));
			const String target_folded = FoldPathCase(target.View());

			if (!options.bKeepLocal && !moving_sources.Contains(target_folded))
			{
				CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(target.View()));

				if (FileExists(local.View()))
				{
					return RemoteError(CR_MAKE_ERROR("Can't move {} to {}: a file already exists there on disk", file.StreamPath, target));
				}
			}

			plan.Moves.PushBack(MakeMoveEntry(file, target.View(), options));
		}

		return plan;
	}

	if (source_pattern.View().Find('*') != kInvalidIndex || source_pattern.View().Contains("..."))
	{
		return RemoteError(CR_MAKE_ERROR("Move takes one file or a folder ending in /..., not {}", options.Source));
	}

	CR_TRY_ASSIGN(const String source_path, workspace.ResolveStreamPath(options.Source, options.CurrentFolder));
	CR_TRY_ASSIGN(String target_path, workspace.ResolveStreamPath(options.Target, options.CurrentFolder));
	const String target_local = JoinPath(workspace.GetRoot(), target_path.View());

	if (options.Target.EndsWith("/") || FolderExists(target_local.View()))
	{
		target_path = JoinStreamPath(target_path.View(), FileNameOf(source_path.View()));
	}

	const String argument[] = {source_path};
	Array<SkippedFile> unmatched;
	CR_TRY_ASSIGN(const Array<MatchedFile> files, MatchWorkspaceFiles(workspace, Span<const String>(argument, 1), StringView(), true, unmatched));

	if (files.Size() != 1)
	{
		return RemoteError(CR_MAKE_ERROR("{} is not a file of the workspace", options.Source));
	}

	if (const Optional<String> reason = WhyNotMovable(files[0], options.Change))
	{
		return RemoteError(CR_MAKE_ERROR("Can't move {}: {}", files[0].StreamPath, *reason));
	}

	if (files[0].StreamPath == target_path)
	{
		return RemoteError(CR_MAKE_ERROR("{} is already at {}", options.Source, target_path));
	}

	if (!options.bKeepLocal && FoldPathCase(files[0].StreamPath.View()) != FoldPathCase(target_path.View()))
	{
		CR_TRY_ASSIGN(const String resolved_target_local, workspace.ToLocalPath(target_path.View()));

		if (FileExists(resolved_target_local.View()))
		{
			return RemoteError(CR_MAKE_ERROR("Can't move {} to {}: a file already exists there on disk", files[0].StreamPath, target_path));
		}
	}

	plan.Moves.PushBack(MakeMoveEntry(files[0], target_path.View(), options));

	return plan;
}

ClientResult<> OpenMoves(
	Workspace& workspace,
	Connection& connection,
	PendingChangeId change,
	Span<const MoveFileEntry> moves,
	bool keep_local,
	MoveResult& out_result)
{
	HaveList& have_list = workspace.GetHaveList();

	for (size_t start = 0; start < moves.Size(); start += kMaxMoveFilesPerRequest)
	{
		const size_t end = std::min(moves.Size(), start + kMaxMoveFilesPerRequest);
		MoveFilesRequest request;
		request.Change = change;
		request.Files.Reserve(end - start);

		for (size_t index = start; index < end; ++index)
		{
			request.Files.PushBack(moves[index]);
		}

		CR_TRY_ASSIGN(MoveFilesResponse response, connection.Request<MoveFilesResponse>(request));

		if (response.Files.Size() != request.Files.Size())
		{
			return RemoteError(CR_MAKE_ERROR("The server answered {} moves of the {} asked", response.Files.Size(), request.Files.Size()));
		}

		HaveListBatch batch;
		Array<size_t> accepted;
		HashSet<String> accepted_sources;

		for (size_t index = 0; index < response.Files.Size(); ++index)
		{
			MovedFileRecord& moved = response.Files[index];
			const MoveFileEntry& entry = request.Files[index];

			if (moved.Target.IsRefused())
			{
				out_result.Refused.PushBack(std::move(moved.Target));
				continue;
			}

			CR_TRY_ASSIGN(const Optional<OpenedRow> before, have_list.FindOpened(entry.SourcePath.View()));
			const String source_folded = FoldPathCase(entry.SourcePath.View());
			const bool same_file = source_folded == FoldPathCase(moved.Target.StreamPath.View());
			const bool source_row_answered = moved.bSourceOpened && FoldPathCase(moved.Source.StreamPath.View()) == source_folded;

			if (!same_file && !source_row_answered)
			{
				batch.OpenedRemoves.PushBack(entry.SourcePath);
			}

			if (before.HasValue() && before->Action == EFileAction::MoveAdd && !before->MoveSource.IsEmpty() && !moved.bSourceOpened && FoldPathCase(before->MoveSource.View()) != source_folded)
			{
				CR_TRY_ASSIGN(Optional<OpenedRow> original, have_list.FindOpened(before->MoveSource.View()));

				if (original.HasValue())
				{
					original->MoveTarget = moved.Target.StreamPath;
					batch.OpenedUpserts.PushBack(std::move(*original));
				}
			}

			if (!same_file)
			{
				const String old_key = MakeShelfResolveTextKey(entry.SourcePath.View());
				CR_TRY_ASSIGN(const Optional<String> pending_shelf, have_list.GetText(old_key.View()));

				if (pending_shelf.HasValue())
				{
					batch.TextClears.PushBack(old_key);
					batch.TextSets.PushBack(StateText{MakeShelfResolveTextKey(moved.Target.StreamPath.View()), *pending_shelf});
				}
			}

			batch.OpenedUpserts.PushBack(ToOpenedRow(moved.Target));

			if (moved.bSourceOpened)
			{
				batch.OpenedUpserts.PushBack(ToOpenedRow(moved.Source));
			}

			accepted.PushBack(index);
			accepted_sources.Insert(source_folded);
		}

		bool has_overlap = false;

		for (const size_t index : accepted)
		{
			const String target_folded = FoldPathCase(response.Files[index].Target.StreamPath.View());

			if (target_folded != FoldPathCase(request.Files[index].SourcePath.View()) && accepted_sources.Contains(target_folded))
			{
				has_overlap = true;
				break;
			}
		}

		Result<> disk_result = [&]() -> Result<> {
			if (keep_local)
			{
				for (const size_t index : accepted)
				{
					const StringView target = response.Files[index].Target.StreamPath.View();
					CR_TRY_ASSIGN(const String target_local, workspace.ToLocalPath(target));

					if (FileExists(target_local.View()))
					{
						CR_TRY(MakeWritable(workspace, target));
					}
				}

				return {};
			}

			if (!has_overlap)
			{
				for (const size_t index : accepted)
				{
					CR_TRY(MoveWorkspaceFile(workspace, request.Files[index].SourcePath.View(), response.Files[index].Target.StreamPath.View()));
				}

				return {};
			}

			struct StagedMove
			{
				String TempPath;
				String TargetPath;
			};

			Array<StagedMove> staged_moves;

			for (const size_t index : accepted)
			{
				CR_TRY_ASSIGN(const String from_local, workspace.ToLocalPath(request.Files[index].SourcePath.View()));

				if (!FileExists(from_local.View()))
				{
					continue;
				}

				const String temp = workspace.MakeTempPath();
				CR_TRY(RenameFile(from_local.View(), temp.View()));
				staged_moves.PushBack(StagedMove{temp, response.Files[index].Target.StreamPath});
			}

			for (const StagedMove& staged_move : staged_moves)
			{
				CR_TRY_ASSIGN(const String to_local, workspace.ToLocalPath(staged_move.TargetPath.View()));
				const StringView folder = FolderOf(to_local.View());

				if (!folder.IsEmpty())
				{
					CR_TRY(CreateFolders(folder));
				}

				CR_TRY(RenameFile(staged_move.TempPath.View(), to_local.View()));
				CR_TRY(SetFileReadOnly(to_local.View(), false));
			}

			return {};
		}();

		if (!disk_result)
		{
			(void)have_list.Apply(batch);

			return RemoteError(std::move(disk_result.error()));
		}

		CR_TRY(have_list.Apply(batch));

		for (const size_t index : accepted)
		{
			out_result.Moved.PushBack(std::move(response.Files[index]));
		}
	}

	return {};
}

ClientResult<MoveResult> MoveFiles(Workspace& workspace, Connection& connection, const MoveOptions& options)
{
	CR_TRY_ASSIGN(MovePlan plan, PlanMoveFiles(workspace, options));
	MoveResult result;
	result.Skipped = std::move(plan.Skipped);
	CR_TRY(OpenMoves(
		workspace,
		connection,
		options.Change,
		Span<const MoveFileEntry>(plan.Moves.Data(), plan.Moves.Size()),
		options.bKeepLocal,
		result));

	return result;
}

} // namespace CR
