// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/HistoryMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

static_assert(
	kMaxRevisionQueriesPerRequest * RevisionQuery::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A ResolveRevisions request with the most queries at their largest must fit one frame");

Result<> ReadView(MemoryByteReader& reader, Array<String>& out_view)
{
	return ReadWireStrings(reader, out_view, kMaxViewLines, ReadWireViewLine, "view lines");
}

Result<> ReadPatterns(MemoryByteReader& reader, Array<String>& out_patterns)
{
	return ReadWireStrings(reader, out_patterns, kMaxPatternsPerRequest, ReadWireStreamPattern, "path patterns");
}

} // namespace

void ListFilesRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stream.View());
	writer.Write(Change);
	WriteWireStrings(writer, View);
	WriteWireStrings(writer, Patterns);
	writer.Write(bIncludeDeleted);
}

Result<> ListFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStreamRoot(reader, Stream, "the stream"));
	CR_TRY(ReadWire(reader, Change, "the change"));
	CR_TRY(ReadView(reader, View));
	CR_TRY(ReadPatterns(reader, Patterns));
	CR_TRY(ReadWireBool(reader, bIncludeDeleted, "whether to include deleted files"));

	return {};
}

void ListFilesResponse::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	WriteWireRecords(writer, Files);
}

Result<> ListFilesResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the change"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxFileRecordsPerFrame, "files"));

	return {};
}

void ListChangedFilesRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stream.View());
	writer.Write(FromChange);
	writer.Write(ToChange);
	WriteWireStrings(writer, View);
	WriteWireStrings(writer, Patterns);
}

Result<> ListChangedFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStreamRoot(reader, Stream, "the stream"));
	CR_TRY(ReadWire(reader, FromChange, "the change to list from"));
	CR_TRY(ReadWire(reader, ToChange, "the change to list to"));
	CR_TRY(ReadView(reader, View));
	CR_TRY(ReadPatterns(reader, Patterns));

	return {};
}

void ListChangedFilesResponse::Write(ByteWriter& writer) const
{
	writer.Write(ToChange);
	WriteWireRecords(writer, Files);
}

Result<> ListChangedFilesResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, ToChange, "the change listed to"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxFileRecordsPerFrame, "files"));

	return {};
}

void ListChangesRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stream.View());
	WriteWireStrings(writer, Patterns);
	writer.Write(UpTo);
	writer.Write(MaxChanges);
	writer.Write(DescriptionLimit);

	if (!UserName.IsEmpty() || !WorkspaceName.IsEmpty() || !DescriptionFilter.IsEmpty() || AfterTime != 0 || BeforeTime != 0)
	{
		writer.WriteString(UserName.View());
		writer.WriteString(WorkspaceName.View());
		writer.WriteString(DescriptionFilter.View());
		writer.Write(AfterTime);
		writer.Write(BeforeTime);
	}
}

Result<> ListChangesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStreamRoot(reader, Stream, "the stream"));
	CR_TRY(ReadPatterns(reader, Patterns));
	CR_TRY(ReadWire(reader, UpTo, "the newest change"));
	CR_TRY(ReadWire(reader, MaxChanges, "the most changes"));
	CR_TRY(ReadWire(reader, DescriptionLimit, "the description limit"));
	UserName.Clear();
	WorkspaceName.Clear();
	DescriptionFilter.Clear();
	AfterTime = 0;
	BeforeTime = 0;

	if (reader.Remaining() > 0)
	{
		CR_TRY(ReadWireString(reader, UserName, kMaxWireNameSize, "the user filter"));
		CR_TRY(ReadWireString(reader, WorkspaceName, kMaxWireNameSize, "the workspace filter"));
		CR_TRY(ReadWireString(reader, DescriptionFilter, kMaxWireTextSize, "the description filter"));
		CR_TRY(ReadWire(reader, AfterTime, "the earliest time"));
		CR_TRY(ReadWire(reader, BeforeTime, "the latest time"));
	}

	return {};
}

void ListChangesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Changes);
}

Result<> ListChangesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Changes, kMaxChangeRecordsPerFrame, "changes");
}

void DescribeChangeRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
}

Result<> DescribeChangeRequest::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Change, "the change");
}

void DescribeChangeResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Change);
	WriteWireRecords(writer, Files);
}

Result<> DescribeChangeResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the change"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxFileRecordsPerFrame, "files"));

	return {};
}

void FileLogRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stream.View());
	writer.WriteString(StreamPath.View());
	writer.Write(UpTo);
	writer.Write(MaxRevisions);
	writer.Write(DescriptionLimit);
}

Result<> FileLogRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStreamRoot(reader, Stream, "the stream"));
	CR_TRY(ReadWireStreamPath(reader, StreamPath, "the file's path"));
	CR_TRY(ReadWire(reader, UpTo, "the newest change"));
	CR_TRY(ReadWire(reader, MaxRevisions, "the most revisions"));
	CR_TRY(ReadWire(reader, DescriptionLimit, "the description limit"));

	return {};
}

void FileLogResponse::Write(ByteWriter& writer) const
{
	writer.Write(File);
	WriteWireRecords(writer, Revisions);
}

Result<> FileLogResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, File, "the file"));
	CR_TRY(ReadWireRecords(reader, Revisions, kMaxRevisionRecordsPerFrame, "revisions"));

	return {};
}

void WriteWire(ByteWriter& writer, const RevisionQuery& query)
{
	writer.WriteString(query.StreamPath.View());
	writer.Write(query.AtChange);
	writer.Write(query.Number);
}

Result<> ReadWire(MemoryByteReader& reader, RevisionQuery& out_query, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_query.StreamPath, field));
	CR_TRY(ReadWire(reader, out_query.AtChange, "a query's change"));
	CR_TRY(ReadWire(reader, out_query.Number, "a query's revision number"));

	if (out_query.Number != 0 && out_query.AtChange != kHeadChange)
	{
		return CR_MAKE_ERROR("A message asks for {} both at a change and by number", out_query.StreamPath);
	}

	return {};
}

void ResolveRevisionsRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stream.View());
	WriteWireRecords(writer, Queries);
}

Result<> ResolveRevisionsRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStreamRoot(reader, Stream, "the stream"));
	CR_TRY(ReadWireRecords(reader, Queries, kMaxRevisionQueriesPerRequest, "revisions"));

	if (Queries.IsEmpty())
	{
		return CR_MAKE_ERROR("A ResolveRevisions request asks for no revisions");
	}

	return {};
}

void ResolveRevisionsResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> ResolveRevisionsResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxRevisionQueriesPerRequest, "revisions");
}

void UpdateChangeRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	writer.WriteString(Description.View());
}

Result<> UpdateChangeRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the change"));
	CR_TRY(ReadWireString(reader, Description, kMaxWireTextSize, "the description"));

	if (Change == ChangeId(0) || Change == kHeadChange)
	{
		return CR_MAKE_ERROR("UpdateChange needs a submitted change number");
	}

	return {};
}

void UpdateChangeResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Change);
}

Result<> UpdateChangeResponse::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Change, "the updated change");
}

} // namespace CR
