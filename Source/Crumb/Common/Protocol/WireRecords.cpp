// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/WireRecords.hpp>

#include <Core/Format.hpp>

namespace CR {

namespace {

Result<> ReadDepotPathOrEmpty(MemoryByteReader& reader, String& out_path, StringView field)
{
	CR_TRY(ReadWireString(reader, out_path, kMaxDepotPathSize, field));

	if (out_path.IsEmpty())
	{
		return {};
	}

	Result<DepotPath> path = DepotPath::Parse(out_path.View());

	if (!path)
	{
		return CR_MAKE_ERROR("A message gives a refused path as {}: {}", field, path.error().Message());
	}

	return {};
}

} // namespace

void WriteWire(ByteWriter& writer, const FileRecord& record)
{
	writer.WriteString(record.StreamPath.View());
	writer.Write(record.File);
	writer.Write(record.Change);
	writer.Write(record.Action);
	WriteWire(writer, record.Type);
	WriteWire(writer, record.ContentId);
	writer.Write(record.Size);
}

Result<> ReadWire(MemoryByteReader& reader, FileRecord& out_record, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_record.StreamPath, field));
	CR_TRY(ReadWire(reader, out_record.File, "a file's id"));
	CR_TRY(ReadWire(reader, out_record.Change, "a file's change"));
	CR_TRY(ReadWireEnum(reader, out_record.Action, "a file's action"));
	CR_TRY(ReadWire(reader, out_record.Type, "a file's type"));
	CR_TRY(ReadWire(reader, out_record.ContentId, "a file's content id"));
	CR_TRY(ReadWire(reader, out_record.Size, "a file's size"));

	return {};
}

void WriteWire(ByteWriter& writer, const ChangeRecord& record)
{
	writer.Write(record.Change);
	writer.Write(record.User);
	writer.WriteString(record.UserName.View());
	writer.WriteString(record.WorkspaceName.View());
	writer.WriteString(record.Stream.View());
	writer.Write(record.Time);
	writer.WriteString(record.Description.View());
}

Result<> ReadWire(MemoryByteReader& reader, ChangeRecord& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Change, field));
	CR_TRY(ReadWire(reader, out_record.User, "a change's user"));
	CR_TRY(ReadWireString(reader, out_record.UserName, kMaxWireNameSize, "a change's user name"));
	CR_TRY(ReadWireString(reader, out_record.WorkspaceName, kMaxWireNameSize, "a change's workspace name"));
	CR_TRY(ReadWireOptionalStreamRoot(reader, out_record.Stream, "a change's stream"));
	CR_TRY(ReadWire(reader, out_record.Time, "a change's time"));
	CR_TRY(ReadWireString(reader, out_record.Description, kMaxWireTextSize, "a change's description"));

	if (out_record.Change != ChangeId(0) && out_record.Stream.IsEmpty())
	{
		return CR_MAKE_ERROR("A message gives change {} with no stream", out_record.Change);
	}

	return {};
}

void WriteWire(ByteWriter& writer, const WorkspaceSpec& spec)
{
	writer.WriteString(spec.Name.View());
	writer.WriteString(spec.Host.View());
	writer.WriteString(spec.Root.View());
	writer.WriteString(spec.Stream.View());
	WriteWireStrings(writer, spec.View);
}

Result<> ReadWire(MemoryByteReader& reader, WorkspaceSpec& out_spec, StringView field)
{
	CR_TRY(ReadWireName(reader, out_spec.Name, field));
	CR_TRY(ReadWireString(reader, out_spec.Host, kMaxWireNameSize, "a workspace's host"));
	CR_TRY(ReadWireString(reader, out_spec.Root, kMaxLocalPathSize, "a workspace's root"));
	CR_TRY(ReadWireStreamRoot(reader, out_spec.Stream, "a workspace's stream"));
	CR_TRY(ReadWireStrings(reader, out_spec.View, kMaxViewLines, ReadWireViewLine, "a workspace's view lines"));

	return {};
}

void WriteWire(ByteWriter& writer, const WorkspaceRecord& record)
{
	writer.Write(record.Workspace);
	writer.Write(record.Owner);
	writer.WriteString(record.OwnerName.View());
	writer.Write(record.CreateTime);
	WriteWire(writer, record.Spec);
}

Result<> ReadWire(MemoryByteReader& reader, WorkspaceRecord& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Workspace, field));
	CR_TRY(ReadWire(reader, out_record.Owner, "a workspace's owner"));
	CR_TRY(ReadWireString(reader, out_record.OwnerName, kMaxWireNameSize, "a workspace's owner name"));
	CR_TRY(ReadWire(reader, out_record.CreateTime, "a workspace's creation time"));
	CR_TRY(ReadWire(reader, out_record.Spec, "a workspace's name"));

	return {};
}

void WriteWire(ByteWriter& writer, const OpenedRecord& record)
{
	writer.WriteString(record.StreamPath.View());
	writer.Write(record.Workspace);
	writer.WriteString(record.WorkspaceName.View());
	writer.WriteString(record.UserName.View());
	writer.Write(record.Change);
	writer.Write(record.Action);
	writer.Write(record.BaseChange);
	WriteWire(writer, record.Type);
	writer.WriteString(record.MoveSource.View());
	writer.Write(record.bLocked);
	writer.Write(record.HeadChange);
	writer.Write(record.bNeedsResolve);
	writer.WriteString(record.LockWorkspaceName.View());
	writer.WriteString(record.LockUserName.View());
	writer.Write(record.LockTime);
	writer.WriteString(record.MoveTarget.View());
	writer.Write(record.Refusal);
}

Result<> ReadWire(MemoryByteReader& reader, OpenedRecord& out_record, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_record.StreamPath, field));
	CR_TRY(ReadWire(reader, out_record.Workspace, "an opened file's workspace"));
	CR_TRY(ReadWireString(reader, out_record.WorkspaceName, kMaxWireNameSize, "an opened file's workspace name"));
	CR_TRY(ReadWireString(reader, out_record.UserName, kMaxWireNameSize, "an opened file's user name"));
	CR_TRY(ReadWire(reader, out_record.Change, "an opened file's pending change"));
	CR_TRY(ReadWireEnum(reader, out_record.Action, "an opened file's action"));
	CR_TRY(ReadWire(reader, out_record.BaseChange, "an opened file's base change"));
	CR_TRY(ReadWire(reader, out_record.Type, "an opened file's type"));
	CR_TRY(ReadWireOptionalStreamPath(reader, out_record.MoveSource, "an opened file's move source"));
	CR_TRY(ReadWireBool(reader, out_record.bLocked, "an opened file's lock"));
	CR_TRY(ReadWire(reader, out_record.HeadChange, "an opened file's head change"));
	CR_TRY(ReadWireBool(reader, out_record.bNeedsResolve, "whether an opened file needs resolve"));
	CR_TRY(ReadWireString(reader, out_record.LockWorkspaceName, kMaxWireNameSize, "an opened file's lock workspace"));
	CR_TRY(ReadWireString(reader, out_record.LockUserName, kMaxWireNameSize, "an opened file's lock user"));
	CR_TRY(ReadWire(reader, out_record.LockTime, "an opened file's lock time"));
	CR_TRY(ReadWireOptionalStreamPath(reader, out_record.MoveTarget, "an opened file's move target"));
	CR_TRY(ReadWireEnum(reader, out_record.Refusal, "an opened file's refusal"));

	return {};
}

void WriteWire(ByteWriter& writer, const PendingChangeRecord& record)
{
	writer.Write(record.Change);
	writer.Write(record.Workspace);
	writer.WriteString(record.WorkspaceName.View());
	writer.WriteString(record.UserName.View());
	writer.Write(record.CreateTime);
	writer.Write(record.OpenedCount);
	writer.WriteString(record.Description.View());
}

Result<> ReadWire(MemoryByteReader& reader, PendingChangeRecord& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Change, field));
	CR_TRY(ReadWire(reader, out_record.Workspace, "a pending change's workspace"));
	CR_TRY(ReadWireString(reader, out_record.WorkspaceName, kMaxWireNameSize, "a pending change's workspace name"));
	CR_TRY(ReadWireString(reader, out_record.UserName, kMaxWireNameSize, "a pending change's user name"));
	CR_TRY(ReadWire(reader, out_record.CreateTime, "a pending change's creation time"));
	CR_TRY(ReadWire(reader, out_record.OpenedCount, "a pending change's opened count"));
	CR_TRY(ReadWireString(reader, out_record.Description, kMaxWireTextSize, "a pending change's description"));

	return {};
}

void WriteWire(ByteWriter& writer, const RevisionRecord& record)
{
	writer.Write(record.Revision);
	writer.Write(record.Change);
	writer.Write(record.Action);
	WriteWire(writer, record.Type);
	WriteWire(writer, record.ContentId);
	writer.Write(record.Size);
	writer.WriteString(record.UserName.View());
	writer.WriteString(record.WorkspaceName.View());
	writer.Write(record.Time);
	writer.WriteString(record.Description.View());
	writer.WriteString(record.SourcePath.View());
	writer.Write(record.SourceChange);
}

Result<> ReadWire(MemoryByteReader& reader, RevisionRecord& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Revision, field));
	CR_TRY(ReadWire(reader, out_record.Change, "a revision's change"));
	CR_TRY(ReadWireEnum(reader, out_record.Action, "a revision's action"));
	CR_TRY(ReadWire(reader, out_record.Type, "a revision's type"));
	CR_TRY(ReadWire(reader, out_record.ContentId, "a revision's content id"));
	CR_TRY(ReadWire(reader, out_record.Size, "a revision's size"));
	CR_TRY(ReadWireString(reader, out_record.UserName, kMaxWireNameSize, "a revision's user name"));
	CR_TRY(ReadWireString(reader, out_record.WorkspaceName, kMaxWireNameSize, "a revision's workspace name"));
	CR_TRY(ReadWire(reader, out_record.Time, "a revision's time"));
	CR_TRY(ReadWireString(reader, out_record.Description, kMaxWireTextSize, "a revision's description"));
	CR_TRY(ReadDepotPathOrEmpty(reader, out_record.SourcePath, "a revision's source path"));
	CR_TRY(ReadWire(reader, out_record.SourceChange, "a revision's source change"));

	return {};
}

void WriteWire(ByteWriter& writer, const ShelfRecord& record)
{
	writer.Write(record.Change);
	writer.Write(record.Owner);
	writer.WriteString(record.OwnerName.View());
	writer.WriteString(record.WorkspaceName.View());
	writer.WriteString(record.Stream.View());
	writer.Write(record.Time);
	writer.Write(record.FileCount);
	writer.Write(record.TotalBytes);
	writer.WriteString(record.Description.View());
}

Result<> ReadWire(MemoryByteReader& reader, ShelfRecord& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Change, field));
	CR_TRY(ReadWire(reader, out_record.Owner, "a shelf's owner"));
	CR_TRY(ReadWireString(reader, out_record.OwnerName, kMaxWireNameSize, "a shelf's owner name"));
	CR_TRY(ReadWireString(reader, out_record.WorkspaceName, kMaxWireNameSize, "a shelf's workspace name"));
	CR_TRY(ReadWireOptionalStreamRoot(reader, out_record.Stream, "a shelf's stream"));
	CR_TRY(ReadWire(reader, out_record.Time, "a shelf's time"));
	CR_TRY(ReadWire(reader, out_record.FileCount, "a shelf's file count"));
	CR_TRY(ReadWire(reader, out_record.TotalBytes, "a shelf's total size"));
	CR_TRY(ReadWireString(reader, out_record.Description, kMaxWireTextSize, "a shelf's description"));

	if (out_record.Change != kDefaultPendingChange && out_record.Stream.IsEmpty())
	{
		return CR_MAKE_ERROR("A message gives shelf {} with no stream", out_record.Change);
	}

	return {};
}

void WriteWire(ByteWriter& writer, const ShelvedFileRecord& record)
{
	writer.WriteString(record.StreamPath.View());
	writer.Write(record.Action);
	writer.Write(record.BaseChange);
	WriteWire(writer, record.Type);
	WriteWire(writer, record.ContentId);
	writer.Write(record.Size);
	writer.WriteString(record.MoveSource.View());
	writer.WriteString(record.MoveTarget.View());
}

Result<> ReadWire(MemoryByteReader& reader, ShelvedFileRecord& out_record, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_record.StreamPath, field));
	CR_TRY(ReadWireEnum(reader, out_record.Action, "a shelved file's action"));
	CR_TRY(ReadWire(reader, out_record.BaseChange, "a shelved file's base change"));
	CR_TRY(ReadWire(reader, out_record.Type, "a shelved file's type"));
	CR_TRY(ReadWire(reader, out_record.ContentId, "a shelved file's content id"));
	CR_TRY(ReadWire(reader, out_record.Size, "a shelved file's size"));
	CR_TRY(ReadWireOptionalStreamPath(reader, out_record.MoveSource, "a shelved file's move source"));
	CR_TRY(ReadWireOptionalStreamPath(reader, out_record.MoveTarget, "a shelved file's move target"));

	return {};
}

} // namespace CR
