// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Administration.hpp>

#include <Crumb/Client/Connection.hpp>
#include <Crumb/Common/Protocol/AdminMessages.hpp>

namespace CR {

ClientResult<CreateDepotResult> CreateDepot(Connection& connection, StringView name)
{
	if (name.IsEmpty())
	{
		return RemoteError(Error(String("A depot needs a name")));
	}

	CreateDepotRequest request;
	request.Name = name;
	CR_TRY_ASSIGN(CreateDepotResponse response, connection.Request<CreateDepotResponse>(request));

	CreateDepotResult result;
	result.Depot = response.Depot;
	result.MainStream = response.MainStream;
	result.MainStreamRoot = std::move(response.MainStreamRoot);
	result.bCreated = response.bCreated;

	return result;
}

ClientResult<CreateUserResult> CreateUser(Connection& connection, StringView name)
{
	if (name.IsEmpty())
	{
		return RemoteError(Error(String("A user needs a name")));
	}

	CreateUserRequest request;
	request.Name = name;
	CR_TRY_ASSIGN(const CreateUserResponse response, connection.Request<CreateUserResponse>(request));

	CreateUserResult result;
	result.User = response.User;
	result.bCreated = response.bCreated;

	return result;
}

} // namespace CR
