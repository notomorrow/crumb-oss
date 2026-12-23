// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/CrumbVersion.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/AdminMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR {

namespace {

DepotResult<> RequireAdmin(const ServerSession& session, EMessageType type)
{
	CR_TRY_ASSIGN(const bool is_admin, session.GetDepot().IsAdministrator(session.GetUser()));

	if (!is_admin)
	{
		return CR_MAKE_DEPOT_ERROR(PermissionDenied, "Only an administrator may send {}, and {} isn't one", type, session.GetUserName());
	}

	return {};
}

DepotResult<DepotRecord> FindDepot(Depot& depot, StringView name)
{
	CR_TRY_ASSIGN(const Array<DepotRecord> depots, depot.ListDepots());
	const String folded = FoldPathCase(name);

	for (const DepotRecord& record : depots)
	{
		if (FoldPathCase(record.Name.View()) == folded)
		{
			return record;
		}
	}

	return CR_MAKE_DEPOT_ERROR(NotFound, "There is no depot {}", name);
}

} // namespace

DepotResult<> HandleCreateDepot(ServerSession& session, const Frame& request)
{
	CR_TRY(RequireAdmin(session, request.Header.Type));
	CR_TRY_ASSIGN(const CreateDepotRequest create, DecodeRequest<CreateDepotRequest>(session, request));
	Depot& depot = session.GetDepot();

	CreateDepotResponse response;
	DepotResult<DepotRecord> created = depot.CreateDepot(create.Name.View());
	response.bCreated = created.has_value();

	if (!created.has_value())
	{
		if (created.error().Code() != EErrorCode::AlreadyExists)
		{
			return std::move(created.error());
		}

		created = FindDepot(depot, create.Name.View());

		if (!created.has_value())
		{
			return std::move(created.error());
		}
	}

	CR_TRY_ASSIGN(const DepotStream main, depot.GetStream(created->MainStream));
	response.Depot = created->Id;
	response.MainStream = main.Id;
	response.MainStreamRoot = main.Root;

	return SendResponse(session, request, response);
}

DepotResult<> HandleCreateUser(ServerSession& session, const Frame& request)
{
	CR_TRY(RequireAdmin(session, request.Header.Type));
	CR_TRY_ASSIGN(const CreateUserRequest create, DecodeRequest<CreateUserRequest>(session, request));

	if (!create.Password.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
			InvalidArgument,
			"This server doesn't keep passwords yet. Make the user without one and issue a token with crumbd user token");
	}

	Depot& depot = session.GetDepot();
	CreateUserResponse response;
	DepotResult<UserId> created = depot.CreateUser(create.Name.View(), "");

	if (created.has_value())
	{
		response.User = *created;
		response.bCreated = true;

		return SendResponse(session, request, response);
	}

	if (created.error().Code() != EErrorCode::AlreadyExists)
	{
		return std::move(created.error());
	}

	CR_TRY_ASSIGN(const DepotUser existing, depot.FindUser(create.Name.View()));
	response.User = existing.Id;
	response.bCreated = false;

	return SendResponse(session, request, response);
}

DepotResult<> HandleGetServerInfo(ServerSession& session, const Frame& request)
{
	CR_TRY(DecodeRequest<GetServerInfoRequest>(session, request));
	Depot& depot = session.GetDepot();

	GetServerInfoResponse response;
	response.ServerId = depot.GetServerId();
	response.CrumbVersion = kCrumbVersion;
	response.ProtocolVersion = session.GetProtocolVersion();
	response.ServerTime = Depot::NowSeconds();
	CR_TRY_ASSIGN(response.LatestChange, depot.GetLatestChange());
	response.UserName = session.GetUserName();

	if (session.GetWorkspace().HasValue())
	{
		response.WorkspaceName = session.GetWorkspace()->Name;
	}

	CR_TRY_ASSIGN(const Array<DepotStream> streams, depot.ListStreams());

	for (const DepotStream& stream : streams)
	{
		if (response.Streams.Size() == kMaxServerInfoStreams)
		{
			break;
		}

		response.Streams.PushBack(stream.Root);
	}

	return SendResponse(session, request, response);
}

} // namespace CR
