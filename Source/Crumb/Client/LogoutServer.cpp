// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/LogoutServer.hpp>

#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Common/Protocol/SessionMessages.hpp>

namespace CR {

ClientResult<LogoutResult> LogoutFromServer(StringView server, StringView credentials_path)
{
	LogoutResult result;
	ClientResult<String> token = FindServerToken(server, credentials_path);

	if (token)
	{
		ClientResult<Connection> connection = Connection::Connect(server);

		if (connection)
		{
			LogoutRequest request;
			request.Token = *token;
			ClientResult<LogoutResponse> response = connection->Request<LogoutResponse>(request);

			if (response)
			{
				result.bReachedServer = true;
				result.bRevoked = response->bRevoked;
			}
		}
	}

	CR_TRY_ASSIGN(result.bHadToken, Logout(server, credentials_path));

	return result;
}

} // namespace CR
