// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(
	EMessageType,
	uint16,
	None = 0x0000,
	Error = 0x0001,

	Hello = 0x0100,
	Login = 0x0101,
	Logout = 0x0102,
	UseWorkspace = 0x0103,

	CreateWorkspace = 0x0200,
	UpdateWorkspace = 0x0201,
	DeleteWorkspace = 0x0202,
	ListWorkspaces = 0x0203,

	ListFiles = 0x0300,
	ListChangedFiles = 0x0301,
	ListChanges = 0x0302,
	DescribeChange = 0x0303,
	FileLog = 0x0304,
	ResolveRevisions = 0x0305,
	UpdateChange = 0x0306,

	OpenFiles = 0x0400,
	RevertFiles = 0x0401,
	ReopenFiles = 0x0402,
	ListOpened = 0x0403,
	LockFiles = 0x0404,
	UnlockFiles = 0x0405,
	MoveFiles = 0x0406,

	CreatePendingChange = 0x0500,
	UpdatePendingChange = 0x0501,
	DeletePendingChange = 0x0502,
	ListPendingChanges = 0x0503,

	GetChunkLists = 0x0600,
	HasChunks = 0x0601,
	PutChunks = 0x0602,
	GetChunks = 0x0603,

	BeginSubmit = 0x0700,
	CommitSubmit = 0x0701,
	SubmitShelf = 0x0702,

	ShelveFiles = 0x0800,
	ListShelves = 0x0801,
	DescribeShelf = 0x0802,
	DeleteShelf = 0x0803,
	UnshelveFiles = 0x0804,

	CreateStream = 0x0900,
	ListStreams = 0x0901,
	CloseStream = 0x0902,
	PlanMerge = 0x0903,
	RecordResolve = 0x0904,
	ScheduleResolve = 0x0905,

	CreateUser = 0x0A00,
	SetPermissions = 0x0A01,
	SetTypeMap = 0x0A02,
	GetServerInfo = 0x0A03,
	CreateDepot = 0x0A04,

	CreateStack = 0x0B00,
	ListStacks = 0x0B01,
	PublishPancake = 0x0B02,
	ListPancakes = 0x0B03,
	GetPancake = 0x0B04,
	WithdrawPancake = 0x0B05);

constexpr bool IsKnownMessageType(EMessageType type)
{
	return type != EMessageType::None && GetEnum<EMessageType>().Contains(type);
}

} // namespace CR
