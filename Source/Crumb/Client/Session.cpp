// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Session.hpp>

#include <Core/Format.hpp>
#include <Crumb/Client/Credentials.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>

namespace CR {

namespace {

Result<Credentials> LoadCredentials(StringView credentials_path, String& out_path)
{
	if (credentials_path.IsEmpty())
	{
		CR_TRY_ASSIGN(out_path, Credentials::GetDefaultPath());
	}
	else
	{
		out_path = credentials_path;
	}

	return Credentials::Load(out_path.View());
}

} // namespace

ClientResult<String> FindServerToken(StringView server, StringView credentials_path)
{
	String path;
	CR_TRY_ASSIGN(const Credentials credentials, LoadCredentials(credentials_path, path));
	Optional<String> token = credentials.FindToken(server);

	if (!token.HasValue())
	{
		return RemoteError(EErrorCode::Unauthenticated, Format("No token is stored for {}; run crumb login -Server {} -Token <token>", server, server));
	}

	return std::move(*token);
}

ClientResult<Connection> ConnectWorkspace(const Workspace& workspace, StringView credentials_path)
{
	const WorkspaceConfig& config = workspace.GetConfig();
	CR_TRY_ASSIGN(const String token, FindServerToken(config.Server.View(), credentials_path));

	return Connection::Open(config.Server.View(), token.View(), config.Name.View());
}

ClientResult<> Login(StringView server, StringView token, StringView credentials_path, String& out_user_name)
{
	if (token.IsEmpty())
	{
		return RemoteError(Error(String("A token is needed: crumb login -Server host:port -Token <token>")));
	}

	CR_TRY_ASSIGN(Connection connection, Connection::Connect(server));
	CR_TRY_ASSIGN(const LoginResponse response, connection.LoginWithToken(token));

	String path;
	CR_TRY_ASSIGN(Credentials credentials, LoadCredentials(credentials_path, path));
	credentials.SetToken(server, token);
	CR_TRY(credentials.Save(path.View()));
	out_user_name = response.UserName;

	return {};
}

ClientResult<bool> Logout(StringView server, StringView credentials_path)
{
	String path;
	CR_TRY_ASSIGN(Credentials credentials, LoadCredentials(credentials_path, path));

	if (!credentials.RemoveToken(server))
	{
		return false;
	}

	CR_TRY(credentials.Save(path.View()));

	return true;
}

} // namespace CR
