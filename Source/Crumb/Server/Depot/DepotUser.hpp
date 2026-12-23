// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(EUserState, uint8, Active = 0, Disabled = 1);

struct DepotUser
{
	UserId Id = {};
	String Name;
	String PasswordHash;
	EUserState State = EUserState::Active;
	uint64 CreatedTime = 0;
};

struct IssuedToken
{
	String Text;
	UserId User = {};
	uint64 ExpiryTime = 0;
};

} // namespace CR
