// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Function.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/ErrorCode.hpp>
#include <Crumb/Server/Depot/DepotLock.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(EDepotResolveHow, uint8, None = 0, Merged = 1, Theirs = 2, Yours = 3, Markers = 4, Edited = 5);

struct DepotAddFile
{
	String Path;
	FileType Type;
};

struct DepotOpenFile
{
	String Path;
	ChangeId HaveChange = {};
	FileType Type;
	bool bTypeFromUser = false;
};

struct DepotMoveFile
{
	String Source;
	String Target;
	ChangeId HaveChange = {};
	FileType Type;
	bool bTypeFromUser = false;
};

struct DepotOpenedFile
{
	String Path;
	PendingChangeId Change = {};
	EFileAction Action = EFileAction::Add;
	ChangeId BaseChange = {};
	FileType Type;
	String MoveSource;
	String MoveTarget;
	bool bNeedsResolve = false;
	bool bLocked = false;
	ChangeId HeadChange = {};
	String LockWorkspaceName;
	String LockUserName;
	uint64 LockTime = 0;
	EErrorCode Refusal = EErrorCode::None;

	CR_FORCEINLINE bool IsRefused() const
	{
		return Refusal != EErrorCode::None;
	}
};

struct DepotMovedFile
{
	DepotOpenedFile Target;
	bool bSourceOpened = false;
	DepotOpenedFile Source;
};

struct DepotResolveEntry
{
	String Path;
	ChangeId NewBase = {};
	EDepotResolveHow How = EDepotResolveHow::Merged;
};

struct DepotRevertedFile
{
	DepotOpenedFile File;
	bool bLockReleased = false;
};

struct DepotBrokenOpen
{
	DepotOpenedFile File;
	DepotLockHolder Holder;
};

struct DepotUnlockResult
{
	Array<DepotOpenedFile> Unlocked;
	Array<DepotBrokenOpen> Broken;
};

struct DepotStreamOpenedFile
{
	DepotOpenedFile File;
	WorkspaceId Workspace = {};
	String WorkspaceName;
	String OwnerName;
};

using DepotOpenedFileCallback = FunctionRef<Result<>(const DepotOpenedFile& file)>;

using DepotStreamOpenedCallback = FunctionRef<Result<>(const DepotStreamOpenedFile& entry)>;

} // namespace CR
