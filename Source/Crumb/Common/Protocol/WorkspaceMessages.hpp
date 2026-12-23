// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

struct CreateWorkspaceRequest
{
	static constexpr EMessageType kType = EMessageType::CreateWorkspace;

	WorkspaceSpec Workspace;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CreateWorkspaceResponse
{
	static constexpr EMessageType kType = EMessageType::CreateWorkspace;

	WorkspaceRecord Workspace;
	bool bCreated = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UpdateWorkspaceRequest
{
	static constexpr EMessageType kType = EMessageType::UpdateWorkspace;

	WorkspaceSpec Workspace;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UpdateWorkspaceResponse
{
	static constexpr EMessageType kType = EMessageType::UpdateWorkspace;

	WorkspaceRecord Workspace;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DeleteWorkspaceRequest
{
	static constexpr EMessageType kType = EMessageType::DeleteWorkspace;

	String Name;
	bool bForce = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DeleteWorkspaceResponse
{
	static constexpr EMessageType kType = EMessageType::DeleteWorkspace;

	bool bDeleted = false;
	uint32 RevertedCount = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListWorkspacesRequest
{
	static constexpr EMessageType kType = EMessageType::ListWorkspaces;

	String OwnerName;
	String Stream;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListWorkspacesResponse
{
	static constexpr EMessageType kType = EMessageType::ListWorkspaces;

	Array<WorkspaceRecord> Workspaces;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR
