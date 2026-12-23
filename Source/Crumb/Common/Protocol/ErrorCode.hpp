// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(
	EErrorCode,
	uint16,
	None = 0,
	Internal = 1,
	InvalidArgument = 2,
	ProtocolVersion = 3,
	Unauthenticated = 4,
	PermissionDenied = 5,
	NotFound = 6,
	AlreadyExists = 7,
	OutOfDate = 8,
	LockedByOther = 9,
	NotOpened = 10,
	NeedsResolve = 11,
	ContentMismatch = 12,
	MissingChunks = 13,
	InUse = 14,
	NoWorkspace = 15);

} // namespace CR
