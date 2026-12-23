// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/SessionMessages.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR {

DepotResult<> HandleHello(ServerSession& session, const Frame& request)
{
	if (session.GetProtocolVersion() != 0)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Hello was already sent on this connection");
	}

	CR_TRY_ASSIGN(const HelloRequest hello, DecodeRequest<HelloRequest>(session, request));

	Result<uint32, RemoteError> agreed = AgreeProtocolVersion(
		hello.ProtocolVersion,
		hello.OldestProtocolVersion,
		kProtocolVersion,
		kOldestProtocolVersion);

	if (!agreed.has_value())
	{
		session.CloseAfterReply();

		return DepotError(
			EErrorCode::ProtocolVersion,
			Format("{} The client is Crumb {} and the server Crumb {}.", agreed.error().Message(), hello.CrumbVersion, kCrumbVersion));
	}

	session.SetProtocolVersion(*agreed);

	const ChunkerSettings& chunker = session.GetContext().Chunker;
	HelloResponse response;
	response.ServerId = session.GetDepot().GetServerId();
	response.ChunkMinSize = chunker.MinSize;
	response.ChunkAverageSize = chunker.AverageSize;
	response.ChunkMaxSize = chunker.MaxSize;
	response.ChunkNormalizationLevel = chunker.NormalizationLevel;
	response.ChunkGearSeed = chunker.GearSeed;

	return SendResponse(session, request, response);
}

DepotResult<> HandleLogin(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const LoginRequest login, DecodeRequest<LoginRequest>(session, request));

	if (login.Method != ELoginMethod::Token)
	{
		return CR_MAKE_DEPOT_ERROR(
			Unauthenticated,
			"This server doesn't take password logins yet. Log in with a token from crumbd user token");
	}

	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const UserId user_id, depot.ValidateToken(login.Token.View()));
	CR_TRY_ASSIGN(const DepotUser user, depot.GetUser(user_id));
	CR_TRY_ASSIGN(const bool admin, depot.IsAdministrator(user.Id));
	session.SetUser(user.Id, user.Name.View(), admin, login.Token.View());

	LoginResponse response;
	response.User = user.Id;
	response.UserName = user.Name;

	return SendResponse(session, request, response);
}

DepotResult<> HandleLogout(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const LogoutRequest logout, DecodeRequest<LogoutRequest>(session, request));
	Depot& depot = session.GetDepot();
	LogoutResponse response;

	if (!logout.Token.IsEmpty())
	{
		DepotResult<UserId> live = depot.ValidateToken(logout.Token.View());

		if (!live.has_value() && live.error().Code() == EErrorCode::Internal)
		{
			return std::move(live.error());
		}

		DepotResult<bool> revoked = depot.RevokeToken(logout.Token.View());

		if (!revoked.has_value() && revoked.error().Code() == EErrorCode::Internal)
		{
			return std::move(revoked.error());
		}

		response.bRevoked = live.has_value() && revoked.has_value() && *revoked;
	}

	session.SetUser(UserId{}, "", false);

	return SendResponse(session, request, response);
}

DepotResult<> HandleUseWorkspace(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const UseWorkspaceRequest use, DecodeRequest<UseWorkspaceRequest>(session, request));
	CR_TRY_ASSIGN(const DepotWorkspace workspace, session.GetDepot().FindWorkspace(use.WorkspaceName.View()));

	if (workspace.Owner != session.GetUser())
	{
		return CR_MAKE_DEPOT_ERROR(
			PermissionDenied,
			"The workspace {} belongs to {}, not {}",
			workspace.Settings.Name,
			workspace.OwnerName,
			session.GetUserName());
	}

	SessionWorkspace bound;
	bound.Id = workspace.Id;
	bound.Name = workspace.Settings.Name;
	bound.Stream = workspace.Settings.Stream;
	bound.StreamRoot = workspace.StreamRoot;
	session.BindWorkspace(bound);

	UseWorkspaceResponse response;
	response.Workspace = workspace.Id;
	response.Stream = workspace.Settings.Stream;
	response.StreamRoot = workspace.StreamRoot;

	return SendResponse(session, request, response);
}

} // namespace CR
