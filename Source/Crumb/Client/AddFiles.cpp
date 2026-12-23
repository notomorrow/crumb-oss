// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/AddFiles.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/DetectFileType.hpp>
#include <Crumb/Client/Workspace/IgnoreRules.hpp>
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

		return AddFile(stream_path->View(), local.View());
	}

	AddFilesResult TakeResult()
	{
		return std::move(mResult);
	}

private:
	ClientResult<> AddFolder(StringView stream_folder, const PathPattern* pattern)
	{
		const String local_folder = stream_folder.IsEmpty() ? String(mWorkspace.GetRoot()) : JoinPath(mWorkspace.GetRoot(), stream_folder);
		Array<ListedFile> listed;
		const StringView skipped[] = {Workspace::kStateFolderName};
		Result<> listing = ListFiles(local_folder.View(), Span<const StringView>(skipped, 1), listed);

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

			CR_TRY(AddFile(stream_path->View(), JoinPath(mWorkspace.GetRoot(), relative.View()).View()));
		}

		return {};
	}

	ClientResult<> AddFile(StringView stream_path, StringView local_path)
	{
		const String folded = FoldPathCase(stream_path);

		if (!mSeen.Insert(folded))
		{
			return {};
		}

		CR_TRY_ASSIGN(const Optional<OpenedRow> opened, mWorkspace.GetHaveList().FindOpened(stream_path));

		if (opened.HasValue())
		{
			Skip(stream_path, Format("already opened for {}", opened->Action).View());

			return {};
		}

		CR_TRY_ASSIGN(const Optional<HaveRow> have, mWorkspace.GetHaveList().Find(stream_path));

		if (have.HasValue())
		{
			Skip(stream_path, "already in the depot");

			return {};
		}

		AddedFile added;
		added.StreamPath = stream_path;

		if (mOptions.Type.HasValue())
		{
			added.Type = *mOptions.Type;
		}
		else
		{
			Result<EFileTypeBase> base = DetectFileTypeBase(local_path);

			if (!base)
			{
				Skip(stream_path, base.error().Message());

				return {};
			}

			added.Type = FileType::Default(*base);
		}

		mResult.Added.PushBack(std::move(added));

		return {};
	}

	void Skip(StringView path, StringView reason)
	{
		mResult.Skipped.PushBack(SkippedFile{String(path), String(reason)});
	}

	Workspace& mWorkspace;
	const IgnoreRules& mRules;
	const AddFilesOptions& mOptions;
	HashSet<String> mSeen;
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
