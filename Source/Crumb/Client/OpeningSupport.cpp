// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/OpeningSupport.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

namespace {

bool HasPatternWildcard(StringView text)
{
	return text.Find('*') != kInvalidIndex || text.Contains("...");
}

StringView PatternFixedFolder(StringView pattern)
{
	size_t folder_end = 0;
	size_t start = 0;

	while (start <= pattern.Size())
	{
		const size_t slash = pattern.Find('/', start);
		const size_t end = slash == kInvalidIndex ? pattern.Size() : slash;

		if (HasPatternWildcard(pattern.Substring(start, end - start)) || slash == kInvalidIndex)
		{
			break;
		}

		folder_end = end;
		start = end + 1;
	}

	return pattern.Substring(0, folder_end);
}

class FileMatcher
{
public:
	FileMatcher(Workspace& workspace, bool include_opened_only, Array<SkippedFile>& out_skipped)
		: mWorkspace(workspace), mbIncludeOpenedOnly(include_opened_only), mSkipped(out_skipped)
	{
	}

	ClientResult<> LoadOpened()
	{
		CR_TRY_ASSIGN(mOpened, mWorkspace.GetHaveList().GetOpened());

		for (size_t index = 0; index < mOpened.Size(); ++index)
		{
			mOpenedIndex.Insert(mOpened[index].FoldedPath, index);
		}

		return {};
	}

	ClientResult<> Match(StringView text, StringView current_folder)
	{
		Result<String> resolved = mWorkspace.ResolveStreamPattern(text, current_folder);

		if (!resolved)
		{
			Skip(text, resolved.error().Message());

			return {};
		}

		String pattern_text = std::move(*resolved);

		if (!HasPatternWildcard(pattern_text.View()))
		{
			if (pattern_text.IsEmpty())
			{
				pattern_text = String("...");
			}
			else if (text.EndsWith("/") || FolderExists(JoinPath(mWorkspace.GetRoot(), pattern_text.View()).View()))
			{
				pattern_text = Format("{}/...", pattern_text);
			}
		}

		if (!HasPatternWildcard(pattern_text.View()))
		{
			return MatchPath(pattern_text.View());
		}

		Result<PathPattern> pattern = PathPattern::Parse(pattern_text.View());

		if (!pattern)
		{
			Skip(text, pattern.error().Message());

			return {};
		}

		const size_t before = mFiles.Size();
		Array<HaveRow> rows;
		CR_TRY(mWorkspace.GetHaveList().ForEach(
			[&](const HaveRow& row) -> Result<> {
				if (pattern->MatchesFolded(row.FoldedPath.View()))
				{
					rows.PushBack(row);
				}

				return {};
			},
			PatternFixedFolder(pattern_text.View())));

		for (HaveRow& row : rows)
		{
			MatchedFile file;
			file.StreamPath = row.Path;
			file.Opened = FindOpened(row.FoldedPath.View());
			file.Have = std::move(row);
			Add(std::move(file));
		}

		if (mbIncludeOpenedOnly)
		{
			for (const OpenedRow& row : mOpened)
			{
				if (pattern->MatchesFolded(row.FoldedPath.View()) && !mSeen.Contains(row.FoldedPath))
				{
					CR_TRY_ASSIGN(const Optional<HaveRow> have, mWorkspace.GetHaveList().Find(row.Path.View()));

					if (!have.HasValue())
					{
						MatchedFile file;
						file.StreamPath = row.Path;
						file.Opened = row;
						Add(std::move(file));
					}
				}
			}
		}

		if (mFiles.Size() == before)
		{
			Skip(text, "no file in the workspace matches it");
		}

		return {};
	}

	Array<MatchedFile> Take()
	{
		return std::move(mFiles);
	}

private:
	ClientResult<> MatchPath(StringView stream_path)
	{
		CR_TRY_ASSIGN(Optional<HaveRow> have, mWorkspace.GetHaveList().Find(stream_path));
		Optional<OpenedRow> opened = FindOpened(FoldPathCase(stream_path).View());

		if (!have.HasValue() && !opened.HasValue())
		{
			Skip(stream_path, "not in the workspace's have list");

			return {};
		}

		if (!have.HasValue() && !mbIncludeOpenedOnly)
		{
			Skip(stream_path, Format("opened for {} and not in the depot yet", opened->Action).View());

			return {};
		}

		MatchedFile file;
		file.StreamPath = have.HasValue() ? have->Path : opened->Path;
		file.Have = std::move(have);
		file.Opened = std::move(opened);
		Add(std::move(file));

		return {};
	}

	Optional<OpenedRow> FindOpened(StringView folded_path) const
	{
		const auto found = mOpenedIndex.Find(String(folded_path));

		if (found == mOpenedIndex.end())
		{
			return {};
		}

		return mOpened[found->Value];
	}

	void Add(MatchedFile file)
	{
		if (mSeen.Insert(FoldPathCase(file.StreamPath.View())))
		{
			mFiles.PushBack(std::move(file));
		}
	}

	void Skip(StringView path, StringView reason)
	{
		mSkipped.PushBack(SkippedFile{String(path), String(reason)});
	}

	Workspace& mWorkspace;
	bool mbIncludeOpenedOnly = false;
	Array<SkippedFile>& mSkipped;
	Array<OpenedRow> mOpened;
	HashMap<String, size_t> mOpenedIndex;
	HashSet<String> mSeen;
	Array<MatchedFile> mFiles;
};

} // namespace

ClientResult<Array<MatchedFile>> MatchWorkspaceFiles(
	Workspace& workspace,
	Span<const String> paths,
	StringView current_folder,
	bool include_opened_only,
	Array<SkippedFile>& out_skipped)
{
	FileMatcher matcher(workspace, include_opened_only, out_skipped);
	CR_TRY(matcher.LoadOpened());

	for (const String& path : paths)
	{
		CR_TRY(matcher.Match(path.View(), current_folder));
	}

	return matcher.Take();
}

ClientResult<> OpenFilesInBatches(
	Workspace& workspace,
	Connection& connection,
	PendingChangeId change,
	EFileAction action,
	Span<const OpenFileEntry> entries,
	OpenedFileVisitor visit,
	OpeningResult& out_result)
{
	for (size_t start = 0; start < entries.Size(); start += kMaxOpenedRecordsPerFrame)
	{
		const size_t end = std::min(entries.Size(), start + kMaxOpenedRecordsPerFrame);
		OpenFilesRequest request;
		request.Change = change;
		request.Action = action;
		request.Files.Reserve(end - start);

		for (size_t index = start; index < end; ++index)
		{
			request.Files.PushBack(entries[index]);
		}

		CR_TRY_ASSIGN(OpenFilesResponse response, connection.Request<OpenFilesResponse>(request));

		if (response.Files.Size() != request.Files.Size())
		{
			return RemoteError(CR_MAKE_ERROR("The server answered {} files of the {} asked to open", response.Files.Size(), request.Files.Size()));
		}

		HaveListBatch batch;

		for (OpenedRecord& record : response.Files)
		{
			if (record.IsRefused())
			{
				out_result.Refused.PushBack(std::move(record));
				continue;
			}

			batch.OpenedUpserts.PushBack(ToOpenedRow(record));
		}

		for (OpenedRecord& record : response.Files)
		{
			if (record.IsRefused())
			{
				continue;
			}

			Result<> visited = visit(record, batch);

			if (!visited)
			{
				(void)workspace.GetHaveList().Apply(batch);

				return RemoteError(std::move(visited.error()));
			}

			out_result.Opened.PushBack(std::move(record));
		}

		CR_TRY(workspace.GetHaveList().Apply(batch));
	}

	return {};
}

Result<> RecordOpenedFiles(Workspace& workspace, Span<const OpenedRecord> records)
{
	HaveListBatch batch;

	for (const OpenedRecord& record : records)
	{
		if (!record.IsRefused())
		{
			batch.OpenedUpserts.PushBack(ToOpenedRow(record));
		}
	}

	return workspace.GetHaveList().Apply(batch);
}

} // namespace CR
