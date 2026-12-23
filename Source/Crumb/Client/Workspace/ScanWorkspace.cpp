// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/ScanWorkspace.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Client/Workspace/IgnoreRules.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/UnicodeNormalization.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <utility>

namespace CR {

namespace {

constexpr uint32 kMaxHashTasks = 16;

struct DiskFile
{
	String StreamPath;
	String Folded;
	String LocalPath;
	uint64 Size = 0;
	int64 WriteTime = 0;
	bool bBadName = false;
};

int32 CompareFolded(StringView left, StringView right)
{
	const size_t common = std::min(left.Size(), right.Size());
	const int32 compared = common == 0 ? 0 : std::memcmp(left.Data(), right.Data(), common);

	if (compared != 0)
	{
		return compared;
	}

	return left.Size() < right.Size() ? -1 : (left.Size() > right.Size() ? 1 : 0);
}

bool ComparesWithBase(EFileAction action)
{
	return action == EFileAction::Edit || action == EFileAction::Integrate;
}

struct PendingHash
{
	size_t Index = 0;
	FileType Type;
};

struct HashOutcome
{
	ContentHash Id;
	bool bHashed = false;
};

class Scanner
{
public:
	Scanner(Workspace& workspace, const IgnoreRules& ignore_rules, const WorkspaceScanOptions& options)
		: mWorkspace(workspace), mIgnoreRules(ignore_rules), mOptions(options)
	{
	}

	Result<WorkspaceScan> Run();

private:
	bool EntersFolder(StringView local_path);
	Result<> ListDisk();
	Result<> LoadOpened();
	void FlushBefore(const StringView* folded);
	void Visit(const HaveRow* have, const DiskFile* disk, const OpenedRow* opened);
	void HashPending();
	Result<> Finish();

	Workspace& mWorkspace;
	const IgnoreRules& mIgnoreRules;
	const WorkspaceScanOptions& mOptions;
	String mFolder;

	Array<DiskFile> mDisk;
	size_t mDiskCursor = 0;
	Array<OpenedRow> mOpened;
	size_t mOpenedCursor = 0;

	Array<PendingHash> mPending;
	Array<HashOutcome> mOutcomes;
	WorkspaceScan mScan;
};

bool Scanner::EntersFolder(StringView local_path)
{
	if (FileNameOf(local_path) == Workspace::kStateFolderName)
	{
		return false;
	}

	const String folded = FoldPathCase(NormalizeToNfc(local_path).View());

	if (!mIgnoreRules.IgnoresFolderFolded(folded.View()))
	{
		return true;
	}

	const Result<bool> has_files = mWorkspace.GetHaveList().HasFiles(folded.View());

	return !has_files || *has_files;
}

Result<> Scanner::ListDisk()
{
	const String root = mFolder.IsEmpty() ? String(mWorkspace.GetRoot()) : JoinPath(mWorkspace.GetRoot(), mFolder.View());
	Array<ListedFile> listed;

	if (FolderExists(root.View()))
	{
		Result<> found = ListFilesEntering(
			root.View(),
			[this](StringView relative_path) {
				return EntersFolder(mFolder.IsEmpty() ? relative_path : JoinPath(mFolder.View(), relative_path).View());
			},
			listed);

		if (!found)
		{
			return CR_MAKE_ERROR("Can't scan the workspace: {}", found.error().Message());
		}
	}

	mDisk.Reserve(listed.Size());

	for (ListedFile& file : listed)
	{
		DiskFile& disk = mDisk.EmplaceBack();
		disk.LocalPath = mFolder.IsEmpty() ? std::move(file.Path) : JoinPath(mFolder.View(), file.Path.View());
		disk.StreamPath = NormalizeToNfc(disk.LocalPath.View());
		disk.Folded = FoldPathCase(disk.StreamPath.View());
		disk.Size = file.Size;
		disk.WriteTime = file.WriteTime;
		disk.bBadName = !ValidateStreamPath(disk.StreamPath.View()).has_value();
	}

	std::sort(mDisk.Data(), mDisk.Data() + mDisk.Size(), [](const DiskFile& left, const DiskFile& right) {
		const int32 compared = CompareFolded(left.Folded.View(), right.Folded.View());

		return compared != 0 ? compared < 0 : left.StreamPath.View() < right.StreamPath.View();
	});

	mScan.NumOnDisk = mDisk.Size();

	return {};
}

Result<> Scanner::LoadOpened()
{
	CR_TRY_ASSIGN(Array<OpenedRow> opened, mWorkspace.GetHaveList().GetOpened());

	if (mFolder.IsEmpty())
	{
		mOpened = std::move(opened);

		return {};
	}

	const String prefix = Format("{}/", FoldPathCase(mFolder.View()));

	for (OpenedRow& row : opened)
	{
		if (row.FoldedPath.View().StartsWith(prefix.View()))
		{
			mOpened.PushBack(std::move(row));
		}
	}

	return {};
}

void Scanner::FlushBefore(const StringView* folded)
{
	for (;;)
	{
		const DiskFile* disk = mDiskCursor < mDisk.Size() ? &mDisk[mDiskCursor] : nullptr;
		const OpenedRow* opened = mOpenedCursor < mOpened.Size() ? &mOpened[mOpenedCursor] : nullptr;

		if (disk != nullptr && folded != nullptr && CompareFolded(disk->Folded.View(), *folded) >= 0)
		{
			disk = nullptr;
		}

		if (opened != nullptr && folded != nullptr && CompareFolded(opened->FoldedPath.View(), *folded) >= 0)
		{
			opened = nullptr;
		}

		if (disk == nullptr && opened == nullptr)
		{
			return;
		}

		if (disk != nullptr && opened != nullptr)
		{
			const int32 compared = CompareFolded(disk->Folded.View(), opened->FoldedPath.View());

			if (compared < 0)
			{
				opened = nullptr;
			}
			else if (compared > 0)
			{
				disk = nullptr;
			}
		}

		mDiskCursor += disk != nullptr ? 1 : 0;
		mOpenedCursor += opened != nullptr ? 1 : 0;
		Visit(nullptr, disk, opened);
	}
}

void Scanner::Visit(const HaveRow* have, const DiskFile* disk, const OpenedRow* opened)
{
	if (have == nullptr && opened == nullptr && mIgnoreRules.IsIgnoredFolded(disk->Folded.View()))
	{
		return;
	}

	WorkspaceFileStatus status;
	status.StreamPath = have != nullptr ? have->Path : (opened != nullptr ? opened->Path : disk->StreamPath);
	Optional<FileType> hash_type;

	if (disk != nullptr)
	{
		status.LocalPath = disk->LocalPath;
		status.bOnDisk = true;
		status.Size = disk->Size;
		status.WriteTime = disk->WriteTime;
	}

	if (have != nullptr)
	{
		status.Have = *have;
	}

	if (opened != nullptr)
	{
		status.Opened = *opened;
	}

	const bool trusted = have != nullptr &&
	                     disk != nullptr &&
	                     !mOptions.bVerify &&
	                     disk->Size == have->Size &&
	                     disk->WriteTime == have->WriteTime;
	const bool surely_differs = have != nullptr &&
	                            disk != nullptr &&
	                            have->Type.Base == EFileTypeBase::Binary &&
	                            disk->Size != have->Size;

	if (opened != nullptr)
	{
		status.State = EWorkspaceFileState::Opened;
		status.bNeedsResolve = opened->bNeedsResolve || (have != nullptr && have->Change > opened->BaseChange);
		status.bDiffersFromBase = true;

		if (ComparesWithBase(opened->Action) && have != nullptr && disk != nullptr)
		{
			const bool same_type_base = opened->Type.Base == have->Type.Base;

			if (trusted && same_type_base)
			{
				status.bDiffersFromBase = false;
			}
			else if (!(surely_differs && same_type_base))
			{
				hash_type = opened->Type;
			}
		}
	}
	else if (have != nullptr && disk != nullptr)
	{
		if (trusted)
		{
			status.State = EWorkspaceFileState::Unchanged;
		}
		else if (surely_differs)
		{
			status.State = EWorkspaceFileState::Hijacked;
		}
		else
		{
			status.State = EWorkspaceFileState::Unchanged;
			hash_type = have->Type;
		}
	}
	else if (have != nullptr)
	{
		status.State = EWorkspaceFileState::Missing;
	}
	else
	{
		status.State = EWorkspaceFileState::Untracked;
		status.bBadName = disk->bBadName;
	}

	if (hash_type.HasValue())
	{
		mPending.PushBack(PendingHash{mScan.Files.Size(), *hash_type});
	}
	else if (status.State == EWorkspaceFileState::Unchanged && !mOptions.bIncludeUnchanged)
	{
		return;
	}

	mScan.Files.PushBack(std::move(status));
}

void Scanner::HashPending()
{
	mOutcomes.Resize(mPending.Size());
	std::atomic<size_t> next{0};
	const String root = mWorkspace.GetRoot();

	auto work = [this, &next, &root]() {
		for (;;)
		{
			const size_t index = next.fetch_add(1, std::memory_order_relaxed);

			if (index >= mPending.Size())
			{
				return;
			}

			const PendingHash& pending = mPending[index];
			const String path = JoinPath(root.View(), mScan.Files[pending.Index].LocalPath.View());
			Result<StoredFormHash> hash = HashStoredForm(path.View(), pending.Type);

			if (hash)
			{
				mOutcomes[index].Id = hash->Id;
				mOutcomes[index].bHashed = true;
			}
		}
	};

	TaskSystem* tasks = mOptions.pTasks;

	if (tasks != nullptr && tasks->IsRunning() && mPending.Size() > 1)
	{
		TaskBatch batch;
		const uint32 count = static_cast<uint32>(std::min<size_t>(kMaxHashTasks, mPending.Size()));

		for (uint32 task = 0; task < count; ++task)
		{
			batch.AddTask(work);
		}

		tasks->EnqueueBatch(&batch);
		batch.AwaitCompletion();
	}

	work();
}

Result<> Scanner::Finish()
{
	Array<HaveRow> refreshed;

	for (size_t index = 0; index < mPending.Size(); ++index)
	{
		WorkspaceFileStatus& status = mScan.Files[mPending[index].Index];
		const HashOutcome& outcome = mOutcomes[index];
		const HaveRow& have = *status.Have;
		const bool same = outcome.bHashed && outcome.Id == have.ContentId;
		status.bHashed = outcome.bHashed;
		status.bUnreadable = !outcome.bHashed;
		status.HashedId = outcome.Id;
		++mScan.NumHashed;

		if (status.State == EWorkspaceFileState::Opened)
		{
			status.bDiffersFromBase = !same;
			continue;
		}

		status.State = same ? EWorkspaceFileState::Unchanged : EWorkspaceFileState::Hijacked;

		if (same && mOptions.bRefreshWriteTimes && (status.Size != have.Size || status.WriteTime != have.WriteTime))
		{
			HaveRow row = have;
			row.Size = status.Size;
			row.WriteTime = status.WriteTime;
			refreshed.PushBack(std::move(row));
		}
	}

	if (!refreshed.IsEmpty())
	{
		CR_TRY(mWorkspace.GetHaveList().Upsert(Span<const HaveRow>(refreshed.Data(), refreshed.Size())));
		mScan.NumRefreshed = refreshed.Size();
	}

	if (!mOptions.bIncludeUnchanged)
	{
		Array<WorkspaceFileStatus> kept;
		kept.Reserve(mScan.Files.Size());

		for (WorkspaceFileStatus& status : mScan.Files)
		{
			if (status.State != EWorkspaceFileState::Unchanged)
			{
				kept.PushBack(std::move(status));
			}
		}

		mScan.Files = std::move(kept);
	}

	return {};
}

Result<WorkspaceScan> Scanner::Run()
{
	mFolder = TrimSlashes(mOptions.Folder);

	if (!mFolder.IsEmpty())
	{
		CR_TRY(ValidateStreamPath(mFolder.View()));
	}

	CR_TRY(ListDisk());
	CR_TRY(LoadOpened());

	CR_TRY(mWorkspace.GetHaveList().ForEach(
		[this](const HaveRow& have) -> Result<> {
			const StringView folded = have.FoldedPath.View();
			FlushBefore(&folded);

			const DiskFile* disk = nullptr;
			const OpenedRow* opened = nullptr;

			if (mDiskCursor < mDisk.Size() && mDisk[mDiskCursor].Folded.View() == folded)
			{
				size_t end = mDiskCursor + 1;

				while (end < mDisk.Size() && mDisk[end].Folded.View() == folded)
				{
					++end;
				}

				size_t chosen = mDiskCursor;

				if (end - mDiskCursor > 1)
				{
					for (size_t index = mDiskCursor; index < end; ++index)
					{
						if (mDisk[index].StreamPath == have.Path)
						{
							chosen = index;
							break;
						}
					}
				}

				disk = &mDisk[chosen];

				for (size_t index = mDiskCursor; index < end; ++index)
				{
					if (index != chosen)
					{
						Visit(nullptr, &mDisk[index], nullptr);
					}
				}

				mDiskCursor = end;
			}

			if (mOpenedCursor < mOpened.Size() && mOpened[mOpenedCursor].FoldedPath.View() == folded)
			{
				opened = &mOpened[mOpenedCursor++];
			}

			Visit(&have, disk, opened);

			return {};
		},
		mFolder.View()));

	FlushBefore(nullptr);
	HashPending();
	CR_TRY(Finish());

	return std::move(mScan);
}

} // namespace

Result<WorkspaceScan> ScanWorkspace(
	Workspace& workspace,
	const IgnoreRules& ignore_rules,
	const WorkspaceScanOptions& options)
{
	Scanner scanner(workspace, ignore_rules, options);

	return scanner.Run();
}

} // namespace CR
