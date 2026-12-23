// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>

namespace CR {









CR_DECLARE_ENUM_TYPED(
	EFileAction,
	uint8,
	Add = 0,
	Edit = 1,
	Delete = 2,
	MoveAdd = 3,
	MoveDelete = 4,
	Branch = 5,
	Integrate = 6);


constexpr bool IsRemovingAction(EFileAction action)
{
	return action == EFileAction::Delete || action == EFileAction::MoveDelete;
}

} // namespace CR
