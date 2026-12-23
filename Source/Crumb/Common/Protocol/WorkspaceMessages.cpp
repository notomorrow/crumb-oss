// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/WorkspaceMessages.hpp>

#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

void CreateWorkspaceRequest::Write(ByteWriter& writer) const
{
	WriteWire(writer, Workspace);
}

Result<> CreateWorkspaceRequest::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Workspace, "the workspace name");
}

void CreateWorkspaceResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Workspace);
	writer.Write(bCreated);
}

Result<> CreateWorkspaceResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Workspace, "the workspace id"));
	CR_TRY(ReadWireBool(reader, bCreated, "whether the workspace was created"));

	return {};
}

void UpdateWorkspaceRequest::Write(ByteWriter& writer) const
{
	WriteWire(writer, Workspace);
}

Result<> UpdateWorkspaceRequest::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Workspace, "the workspace name");
}

void UpdateWorkspaceResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Workspace);
}

Result<> UpdateWorkspaceResponse::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Workspace, "the workspace id");
}

void DeleteWorkspaceRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Name.View());
	writer.Write(bForce);
}

Result<> DeleteWorkspaceRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireName(reader, Name, "the workspace name"));
	CR_TRY(ReadWireBool(reader, bForce, "whether to force the delete"));

	return {};
}

void DeleteWorkspaceResponse::Write(ByteWriter& writer) const
{
	writer.Write(bDeleted);
	writer.Write(RevertedCount);
}

Result<> DeleteWorkspaceResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireBool(reader, bDeleted, "whether the workspace was deleted"));
	CR_TRY(ReadWire(reader, RevertedCount, "the reverted file count"));

	return {};
}

void ListWorkspacesRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(OwnerName.View());
	writer.WriteString(Stream.View());
}

Result<> ListWorkspacesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireString(reader, OwnerName, kMaxWireNameSize, "the owner name"));
	CR_TRY(ReadWireOptionalStreamRoot(reader, Stream, "the stream"));

	return {};
}

void ListWorkspacesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Workspaces);
}

Result<> ListWorkspacesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Workspaces, kMaxWorkspaceRecordsPerFrame, "workspaces");
}

} // namespace CR
