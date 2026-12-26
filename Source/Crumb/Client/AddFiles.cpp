// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/AddFiles.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/DetectFileType.hpp>
#include <Crumb/Client/Workspace/IgnoreRules.hpp>
#include <Crumb/Client/Workspace/UnicodeNormalization.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

namespace CR {

namespace {

bool HasWildcard(StringView text)
{
	return text.Find('*') != kInvalidIndex || text.Contains("...");
}

StringView FixedFolderOf(StringView pattern)
{
	size_t folder_end = 0;
	size_t start = 0;

	while (start <= pattern.Size())
	{
		size_t slash = pattern.Find('/', start);
		const size_t end = slash == kInvalidIndex ? pattern.Size() : slash;

		if (HasWildcard(pattern.Substring(start, end - start)) || slash == kInvalidIndex)
		{
			break;
		}

		folder_end = end;
		start = end + 1;
	}

	return pattern.Substring(0, folder_end);
}

class AddPlanner
{
public:
	AddPlanner(Workspace& workspace, const IgnoreRules& rules, const AddFilesOptions& options)
		: mWorkspace(workspace), mRules(rules), mOptions(options)
	{
	}

	ClientResult<> Init()
	{
		CR_TRY_ASSIGN(const Array<OpenedRow> opened_rows, mWorkspace.GetHaveList().GetOpened());
		mOpened.Reserve(opened_rows.Size());

		for (const OpenedRow& row : opened_rows)
		{
			mOpened.Insert(row.FoldedPath, row.Action);
		}

		return {};
	}

	ClientResult<> AddArgument(StringView text)
	{
		if (HasWildcard(text))
		{
			Result<String> pattern_text = mWorkspace.ResolveStreamPattern(text, mOptions.CurrentFolder);

			if (!pattern_text)
			{
				Skip(text, pattern_text.error().Message());

				return {};
			}

			CR_TRY_ASSIGN(const PathPattern pattern, PathPattern::Parse(pattern_text->View()));
			const StringView folder = FixedFolderOf(pattern_text->View());
			const size_t before = mResult.Added.Size();
			CR_TRY(AddFolder(folder, &pattern));

			if (mResult.Added.Size() == before)
			{
				Skip(text, "no file matches it");
			}

			return {};
		}

		Result<String> stream_path = mWorkspace.ResolveStreamPath(text, mOptions.CurrentFolder);

		if (!stream_path)
		{
			Result<String> as_pattern = mWorkspace.ResolveStreamPattern(text, mOptions.CurrentFolder);

			if (as_pattern && (as_pattern->IsEmpty() || as_pattern->View() == "..."))
			{
				return AddFolder(StringView(), nullptr);
			}

			Skip(text, stream_path.error().Message());

			return {};
		}

		const String local = stream_path->IsEmpty() ? String(mWorkspace.GetRoot()) : JoinPath(mWorkspace.GetRoot(), stream_path->View());

		if (FolderExists(local.View()))
		{
			return AddFolder(stream_path->View(), nullptr);
		}

		if (!FileExists(local.View()))
		{
			Skip(stream_path->View(), "no such file");

			return {};
		}

		CR_TRY(QueueFile(stream_path->View(), local.View()));
		FlushPendingDetects();

		return {};
	}

	AddFilesResult TakeResult()
	{
		FlushPendingDetects();

		return std::move(mResult);
	}

private:
	struct PendingDetect
	{
		String StreamPath;
		String LocalPath;
	};

	ClientResult<> AddFolder(StringView stream_folder, const PathPattern* pattern)
	{
		const String local_folder = stream_folder.IsEmpty() ? String(mWorkspace.GetRoot()) : JoinPath(mWorkspace.GetRoot(), stream_folder);
		Array<ListedFile> listed;
		Result<> listing = ListFilesEntering(
			local_folder.View(),
			[&](StringView relative_folder) {
				if (FileNameOf(relative_folder) == Workspace::kStateFolderName)
				{
					return false;
				}

				const String full_relative = stream_folder.IsEmpty()
				                                 ? String(relative_folder)
				                                 : JoinPath(stream_folder, relative_folder);
				const String folded = FoldPathCase(NormalizeToNfc(full_relative.View()).View());

				return !mRules.IgnoresFolderFolded(folded.View());
			},
			listed);

		if (!listing && listed.IsEmpty())
		{
			return RemoteError(CR_MAKE_ERROR("Can't list {}: {}", local_folder, listing.error().Message()));
		}

		for (const ListedFile& file : listed)
		{
			const String relative = stream_folder.IsEmpty() ? String(file.Path) : Format("{}/{}", stream_folder, file.Path);
			Result<String> stream_path = mWorkspace.LocalNameToStreamPath(relative.View());

			if (!stream_path)
			{
				Skip(relative.View(), "the depot refuses this name");
				continue;
			}

			if (pattern != nullptr && !pattern->Matches(stream_path->View()))
			{
				continue;
			}

			if (mRules.IsIgnored(stream_path->View()))
			{
				continue;
			}

			CR_TRY(QueueFile(stream_path->View(), JoinPath(mWorkspace.GetRoot(), relative.View()).View()));
		}

		FlushPendingDetects();

		return {};
	}

	ClientResult<> QueueFile(StringView stream_path, StringView local_path)
	{
		const String folded = FoldPathCase(stream_path);

		if (!mSeen.Insert(folded))
		{
			return {};
		}

		if (const auto opened = mOpened.Find(folded); opened != mOpened.end())
		{
			Skip(stream_path, Format("already opened for {}", opened->Value).View());

			return {};
		}

		CR_TRY_ASSIGN(const Optional<HaveRow> have, mWorkspace.GetHaveList().Find(stream_path));

		if (have.HasValue())
		{
			Skip(stream_path, "already in the depot");

			return {};
		}

		if (mOptions.Type.HasValue())
		{
			mResult.Added.PushBack(AddedFile{String(stream_path), *mOptions.Type});

			return {};
		}

		mPendingDetects.PushBack(PendingDetect{String(stream_path), String(local_path)});

		return {};
	}

	void FlushPendingDetects()
	{
		if (mPendingDetects.IsEmpty())
		{
			return;
		}

		struct DetectOutcome
		{
			Optional<EFileTypeBase> Base;
			String ErrorMessage;
		};

		Array<DetectOutcome> outcomes;
		outcomes.Resize(mPendingDetects.Size());

		auto detect_one = [&](uint32 index) {
			Result<EFileTypeBase> base = DetectFileTypeBase(mPendingDetects[index].LocalPath.View());

			if (base)
			{
				outcomes[index].Base = *base;
			}
			else
			{
				outcomes[index].ErrorMessage = String(base.error().Message());
			}
		};

		if (mOptions.pTasks != nullptr && mOptions.pTasks->IsRunning() && mPendingDetects.Size() >= 2)
		{
			mOptions.pTasks->ParallelForEach(static_cast<uint32>(mPendingDetects.Size()), detect_one);
		}
		else
		{
			for (uint32 index = 0; index < mPendingDetects.Size(); ++index)
			{
				detect_one(index);
			}
		}

		for (size_t index = 0; index < mPendingDetects.Size(); ++index)
		{
			if (outcomes[index].Base.HasValue())
			{
				mResult.Added.PushBack(AddedFile{std::move(mPendingDetects[index].StreamPath), FileType::Default(*outcomes[index].Base)});
			}
			else
			{
				Skip(mPendingDetects[index].StreamPath.View(), outcomes[index].ErrorMessage.View());
			}
		}

		mPendingDetects.Clear();
	}

	void Skip(StringView path, StringView reason)
	{
		mResult.Skipped.PushBack(SkippedFile{String(path), String(reason)});
	}

	Workspace& mWorkspace;
	const IgnoreRules& mRules;
	const AddFilesOptions& mOptions;
	HashMap<String, EFileAction> mOpened;
	HashSet<String> mSeen;
	Array<PendingDetect> mPendingDetects;
	AddFilesResult mResult;
};

} // namespace

ClientResult<AddFilesResult> PlanAddFiles(Workspace& workspace, const AddFilesOptions& options)
{
	if (options.Paths.IsEmpty())
	{
		return RemoteError(Error(String("Name the files to add")));
	}

	CR_TRY_ASSIGN(const IgnoreRules rules, IgnoreRules::Load(workspace.GetIgnorePath().View()));
	AddPlanner planner(workspace, rules, options);
	CR_TRY(planner.Init());

	for (const String& path : options.Paths)
	{
		CR_TRY(planner.AddArgument(path.View()));
	}

	return planner.TakeResult();
}

ClientResult<AddFilesResult> AddFiles(Workspace& workspace, Connection& connection, const AddFilesOptions& options)
{
	CR_TRY_ASSIGN(AddFilesResult plan, PlanAddFiles(workspace, options));
	AddFilesResult result;
	result.Skipped = std::move(plan.Skipped);

	for (size_t start = 0; start < plan.Added.Size(); start += kMaxOpenedRecordsPerFrame)
	{
		const size_t end = std::min(plan.Added.Size(), start + kMaxOpenedRecordsPerFrame);
		OpenFilesRequest request;
		request.Change = options.Change;
		request.Action = EFileAction::Add;
		request.Files.Reserve(end - start);

		for (size_t index = start; index < end; ++index)
		{
			OpenFileEntry& entry = request.Files.EmplaceBack();
			entry.StreamPath = plan.Added[index].StreamPath;
			entry.BaseChange = ChangeId(0);
			entry.Type = plan.Added[index].Type;
			entry.bTypeFromUser = options.Type.HasValue();
		}

		CR_TRY_ASSIGN(const OpenFilesResponse response, connection.Request<OpenFilesResponse>(request));

		if (response.Files.Size() != request.Files.Size())
		{
			return RemoteError(CR_MAKE_ERROR("The server answered {} files of the {} opened", response.Files.Size(), request.Files.Size()));
		}

		Array<OpenedRow> rows;
		rows.Reserve(response.Files.Size());

		for (const OpenedRecord& record : response.Files)
		{
			if (record.IsRefused())
			{
				result.Skipped.PushBack(SkippedFile{record.StreamPath, Format("refused by server ({})", record.Refusal)});
				continue;
			}

			rows.PushBack(ToOpenedRow(record));
			result.Added.PushBack(AddedFile{record.StreamPath, record.Type});
		}

		if (!rows.IsEmpty())
		{
			CR_TRY(workspace.GetHaveList().UpdateOpened(Span<const OpenedRow>(rows.Data(), rows.Size()), Span<const String>()));
		}
	}

	return result;
}

} // namespace CR
