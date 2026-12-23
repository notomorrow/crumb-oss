// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

class Connection;

struct CreateDepotResult
{
	DepotId Depot = {};
	StreamId MainStream = {};
	String MainStreamRoot;
	bool bCreated = false;
};

ClientResult<CreateDepotResult> CreateDepot(Connection& connection, StringView name);

struct CreateUserResult
{
	UserId User = {};
	bool bCreated = false;
};

ClientResult<CreateUserResult> CreateUser(Connection& connection, StringView name);

} // namespace CR
