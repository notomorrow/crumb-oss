// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/PrintFile.hpp>

#include <Core/Format.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/RevisionSpec.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>

namespace CR {

namespace {

ClientResult<FileRecord> FindRevisionAtChange(Connection& connection, StringView stream, StringView stream_path, ChangeId change)
{
	ListFilesRequest request;
	request.Stream = stream;
	request.Change = change;
	request.Patterns.PushBack(String(stream_path));
	const String folded = FoldPathCase(stream_path);
	Optional<FileRecord> found;
	CR_TRY(connection.RequestStream<ListFilesResponse>(request, [&](ListFilesResponse&& frame) -> Result<> {
		for (FileRecord& record : frame.Files)
		{
			if (FoldPathCase(record.StreamPath.View()) == folded)
			{
				found = std::move(record);
			}
		}

		return {};
	}));

	if (!found.HasValue())
	{
		return RemoteError(EErrorCode::NotFound, change == kHeadChange ? Format("{}/{} is not in the stream at head", stream, stream_path) : Format("{}/{} is not in the stream at change {}", stream, stream_path, change));
	}

	return std::move(*found);
}

ClientResult<FileRecord> FindRevisionNumber(Connection& connection, StringView stream, StringView stream_path, uint32 number)
{
	FileLogRequest request;
	request.Stream = stream;
	request.StreamPath = stream_path;
	Optional<FileRecord> found;
	CR_TRY(connection.RequestStream<FileLogResponse>(request, [&](FileLogResponse&& frame) -> Result<> {
		for (RevisionRecord& revision : frame.Revisions)
		{
			if (revision.Revision == number)
			{
				FileRecord record;
				record.StreamPath = stream_path;
				record.File = frame.File;
				record.Change = revision.Change;
				record.Action = revision.Action;
				record.Type = revision.Type;
				record.ContentId = revision.ContentId;
				record.Size = revision.Size;
				found = std::move(record);
			}
		}

		return {};
	}));

	if (!found.HasValue())
	{
		return RemoteError(EErrorCode::NotFound, Format("{}/{} has no revision #{}", stream, stream_path, number));
	}

	return std::move(*found);
}

} // namespace

ClientResult<PrintedFile> PrintFile(
	Workspace* workspace,
	Connection& connection,
	StringView spec,
	StringView current_folder,
	ChunkCache* cache,
	ContentSink sink)
{
	CR_TRY_ASSIGN(const RevisionSpec parsed, RevisionSpec::Parse(spec));

	if (parsed.Path.IsEmpty())
	{
		return RemoteError(CR_MAKE_ERROR("'{}' names no file", spec));
	}

	PrintedFile printed;
	String stream_path;

	if (parsed.Path.View().StartsWith("//"))
	{
		CR_TRY_ASSIGN(const DepotPath depot_path, DepotPath::Parse(parsed.Path.View()));
		printed.Stream = depot_path.StreamRoot();
		stream_path = depot_path.StreamPath();
	}
	else
	{
		if (workspace == nullptr)
		{
			return RemoteError(CR_MAKE_ERROR("'{}' is not a depot path, and there is no workspace to read it in", parsed.Path));
		}

		printed.Stream = workspace->GetConfig().Stream;
		CR_TRY_ASSIGN(stream_path, workspace->ResolveStreamPath(parsed.Path.View(), current_folder));
	}

	if (!parsed.HasRevision() || parsed.Revision.Is<RevisionHead>())
	{
		CR_TRY_ASSIGN(printed.File, FindRevisionAtChange(connection, printed.Stream.View(), stream_path.View(), kHeadChange));
	}
	else if (const RevisionAtChange* at_change = parsed.Revision.TryGet<RevisionAtChange>())
	{
		CR_TRY_ASSIGN(printed.File, FindRevisionAtChange(connection, printed.Stream.View(), stream_path.View(), at_change->Change));
	}
	else if (const RevisionNumber* number = parsed.Revision.TryGet<RevisionNumber>())
	{
		CR_TRY_ASSIGN(printed.File, FindRevisionNumber(connection, printed.Stream.View(), stream_path.View(), number->Number));
	}
	else if (parsed.Revision.Is<RevisionHave>())
	{
		if (workspace == nullptr || FoldPathCase(printed.Stream.View()) != FoldPathCase(workspace->GetConfig().Stream.View()))
		{
			return RemoteError(CR_MAKE_ERROR("#have needs a file of this workspace's stream"));
		}

		CR_TRY_ASSIGN(const Optional<HaveRow> have, workspace->GetHaveList().Find(stream_path.View()));

		if (!have.HasValue())
		{
			return RemoteError(EErrorCode::NotFound, Format("The workspace doesn't have {}", stream_path));
		}

		CR_TRY_ASSIGN(printed.File, FindRevisionAtChange(connection, printed.Stream.View(), stream_path.View(), have->Change));
	}
	else if (const RevisionShelf* shelf = parsed.Revision.TryGet<RevisionShelf>())
	{
		const String pattern[] = {stream_path};
		CR_TRY_ASSIGN(const ShelfDescription described, DescribeShelf(connection, shelf->Change, Span<const String>(pattern, 1)));

		if (FoldPathCase(described.Shelf.Stream.View()) != FoldPathCase(printed.Stream.View()))
		{
			return RemoteError(
				EErrorCode::NotFound,
				Format("Shelf {} is in stream {}, not {}", shelf->Change, described.Shelf.Stream, printed.Stream));
		}

		const String folded = FoldPathCase(stream_path.View());
		bool found = false;

		for (const ShelvedFileRecord& sf : described.Files)
		{
			if (FoldPathCase(sf.StreamPath.View()) == folded)
			{
				printed.File.StreamPath = sf.StreamPath;
				printed.File.Action = sf.Action;
				printed.File.Type = sf.Type;
				printed.File.ContentId = sf.ContentId;
				printed.File.Size = sf.Size;
				found = true;
				break;
			}
		}

		if (!found)
		{
			return RemoteError(EErrorCode::NotFound, Format("{} is not on shelf {}", stream_path, shelf->Change));
		}
	}

	if (IsRemovingAction(printed.File.Action))
	{
		return RemoteError(EErrorCode::NotFound, Format("{} was deleted at that revision and has no content", spec));
	}

	if (printed.File.ContentId.IsZero())
	{
		return RemoteError(EErrorCode::NotFound, Format("{} has no stored content at that revision because it was pruned by KeepHead", spec));
	}

	CR_TRY_ASSIGN(printed.Download, ReadContent(connection, cache, printed.File.ContentId, printed.File.Size, sink));

	return printed;
}

} // namespace CR
