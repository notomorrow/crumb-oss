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
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

struct CreatePendingChangeRequest
{
	static constexpr EMessageType kType = EMessageType::CreatePendingChange;

	UUID CreateKey = UUID::Invalid();
	String Description;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CreatePendingChangeResponse
{
	static constexpr EMessageType kType = EMessageType::CreatePendingChange;

	PendingChangeRecord Change;
	bool bCreated = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UpdatePendingChangeRequest
{
	static constexpr EMessageType kType = EMessageType::UpdatePendingChange;

	PendingChangeId Change = {};
	String Description;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UpdatePendingChangeResponse
{
	static constexpr EMessageType kType = EMessageType::UpdatePendingChange;

	PendingChangeRecord Change;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DeletePendingChangeRequest
{
	static constexpr EMessageType kType = EMessageType::DeletePendingChange;

	PendingChangeId Change = {};

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DeletePendingChangeResponse
{
	static constexpr EMessageType kType = EMessageType::DeletePendingChange;

	bool bDeleted = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListPendingChangesRequest
{
	static constexpr EMessageType kType = EMessageType::ListPendingChanges;

	bool bAllWorkspaces = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListPendingChangesResponse
{
	static constexpr EMessageType kType = EMessageType::ListPendingChanges;

	Array<PendingChangeRecord> Changes;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR
