// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/FindMovedFiles.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

namespace CR {

namespace {

struct MoveCandidate
{
	size_t Missing = 0;
	size_t Untracked = 0;
	bool bSameName = false;
};

bool CanMoveFrom(const WorkspaceFileStatus& file)
{
	return file.State == EWorkspaceFileState::Missing && file.Have.HasValue() && file.Have->Size != 0;
}

bool CanMoveTo(const WorkspaceFileStatus& file)
{
	return file.State == EWorkspaceFileState::Untracked && !file.bBadName && file.Size != 0;
}

String FoldedFileName(StringView stream_path)
{
	return FoldPathCase(FileNameOf(stream_path));
}

} // namespace

Array<MoveCandidateHash> ListMoveCandidateHashes(const WorkspaceScan& scan)
{
	HashMap<uint64, Array<FileType>> types_by_size;

	for (const WorkspaceFileStatus& file : scan.Files)
	{
		if (CanMoveFrom(file))
		{
			Array<FileType>& types = types_by_size[file.Have->Size];

			if (!types.Contains(file.Have->Type))
			{
				types.PushBack(file.Have->Type);
			}
		}
	}

	Array<MoveCandidateHash> hashes;

	if (types_by_size.IsEmpty())
	{
		return hashes;
	}

	for (size_t index = 0; index < scan.Files.Size(); ++index)
	{
		const WorkspaceFileStatus& file = scan.Files[index];

		if (!CanMoveTo(file))
		{
			continue;
		}

		const auto types = types_by_size.Find(file.Size);

		if (types == types_by_size.end())
		{
			continue;
		}

		for (const FileType& type : types->Value)
		{
			MoveCandidateHash& hash = hashes.EmplaceBack();
			hash.FileIndex = index;
			hash.Type = type;
		}
	}

	return hashes;
}

void PairMovedFiles(WorkspaceScan& scan, Span<const MoveCandidateHash> hashes)
{
	Array<WorkspaceFileStatus>& files = scan.Files;

	struct UntrackedHashEntry
	{
		size_t FileIndex = 0;
		FileType Type;
		String FoldedName;
	};

	HashMap<ContentHash, Array<UntrackedHashEntry>> untracked_by_hash;
	Array<String> folded_names;
	folded_names.Resize(files.Size());

	for (size_t index = 0; index < hashes.Size(); ++index)
	{
		const MoveCandidateHash& hash = hashes[index];

		if (!hash.bHashed || hash.FileIndex >= files.Size() || !CanMoveTo(files[hash.FileIndex]))
		{
			continue;
		}

		if (folded_names[hash.FileIndex].IsEmpty())
		{
			folded_names[hash.FileIndex] = FoldedFileName(files[hash.FileIndex].StreamPath.View());
		}

		Array<UntrackedHashEntry>& bucket = untracked_by_hash[hash.Id];
		bool duplicate = false;

		for (const UntrackedHashEntry& existing : bucket)
		{
			if (existing.FileIndex == hash.FileIndex && existing.Type == hash.Type)
			{
				duplicate = true;
				break;
			}
		}

		if (!duplicate)
		{
			bucket.PushBack(UntrackedHashEntry{hash.FileIndex, hash.Type, folded_names[hash.FileIndex]});
		}
	}

	if (untracked_by_hash.IsEmpty())
	{
		return;
	}

	Array<MoveCandidate> candidates;
	Array<uint32> counts;
	Array<uint32> same_name_counts;
	counts.Resize(files.Size(), 0);
	same_name_counts.Resize(files.Size(), 0);

	for (size_t missing = 0; missing < files.Size(); ++missing)
	{
		const WorkspaceFileStatus& from = files[missing];

		if (!CanMoveFrom(from))
		{
			continue;
		}

		const auto bucket = untracked_by_hash.Find(from.Have->ContentId);

		if (bucket == untracked_by_hash.end())
		{
			continue;
		}

		const String from_name = FoldedFileName(from.StreamPath.View());

		for (const UntrackedHashEntry& entry : bucket->Value)
		{
			if (entry.Type != from.Have->Type || files[entry.FileIndex].Size != from.Have->Size)
			{
				continue;
			}

			const bool same_name = entry.FoldedName == from_name;
			candidates.PushBack(MoveCandidate{missing, entry.FileIndex, same_name});
			++counts[missing];
			++counts[entry.FileIndex];

			if (same_name)
			{
				++same_name_counts[missing];
				++same_name_counts[entry.FileIndex];
			}
		}
	}

	for (const MoveCandidate& candidate : candidates)
	{
		const bool only = counts[candidate.Missing] == 1 && counts[candidate.Untracked] == 1;
		const bool only_by_name = candidate.bSameName &&
		                          same_name_counts[candidate.Missing] == 1 &&
		                          same_name_counts[candidate.Untracked] == 1;

		if (only || only_by_name)
		{
			files[candidate.Missing].MoveTarget = files[candidate.Untracked].StreamPath;
			files[candidate.Untracked].MoveSource = files[candidate.Missing].StreamPath;
		}
	}
}

void FindMovedFiles(const Workspace& workspace, WorkspaceScan& scan, TaskSystem* tasks)
{
	Array<MoveCandidateHash> hashes = ListMoveCandidateHashes(scan);

	if (hashes.IsEmpty())
	{
		return;
	}

	const StringView root = workspace.GetRoot();

	auto hash_one = [&](uint32 index) {
		MoveCandidateHash& candidate = hashes[index];
		const String path = JoinPath(root, scan.Files[candidate.FileIndex].LocalPath.View());
		Result<StoredFormHash> hash = HashStoredForm(path.View(), candidate.Type);

		if (hash)
		{
			candidate.Id = hash->Id;
			candidate.bHashed = true;
		}
	};

	if (tasks != nullptr && tasks->IsRunning() && hashes.Size() > 1)
	{
		tasks->ParallelForEach(static_cast<uint32>(hashes.Size()), hash_one);
	}
	else
	{
		for (uint32 index = 0; index < hashes.Size(); ++index)
		{
			hash_one(index);
		}
	}

	scan.NumHashed += hashes.Size();
	PairMovedFiles(scan, Span<const MoveCandidateHash>(hashes.Data(), hashes.Size()));
}

} // namespace CR
