// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/WorkspaceMessages.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR {

namespace {


DepotResult<DepotWorkspaceSettings> MakeSettings(Depot& depot, const WorkspaceSpec& spec)
{
	CR_TRY_ASSIGN(const DepotStream stream, depot.FindStream(spec.Stream.View()));

	DepotWorkspaceSettings settings;
	settings.Name = spec.Name;
	settings.Host = spec.Host;
	settings.Root = spec.Root;
	settings.Stream = stream.Id;
	settings.View = spec.View;

	return settings;
}


bool IsSameWorkspace(const DepotWorkspace& workspace, UserId owner, const DepotWorkspaceSettings& settings)
{
	return workspace.Owner == owner && workspace.Settings.Name == settings.Name && workspace.Settings.Host == settings.Host && workspace.Settings.Root == settings.Root && workspace.Settings.Stream == settings.Stream && workspace.Settings.View == settings.View;
}

} // namespace

DepotResult<> HandleCreateWorkspace(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const CreateWorkspaceRequest create, DecodeRequest<CreateWorkspaceRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotWorkspaceSettings settings, MakeSettings(depot, create.Workspace));

	CreateWorkspaceResponse response;
	DepotResult<DepotWorkspace> created = depot.CreateWorkspace(session.GetUser(), settings);

	if (created.has_value())
	{
		response.Workspace = MakeWorkspaceRecord(*created);
		response.bCreated = true;

		return SendResponse(session, request, response);
	}

	if (created.error().Code() != EErrorCode::AlreadyExists)
	{
		return std::move(created.error());
	}

	DepotResult<DepotWorkspace> existing = depot.FindWorkspace(settings.Name.View());

	if (!existing.has_value() || !IsSameWorkspace(*existing, session.GetUser(), settings))
	{
		return std::move(created.error());
	}

	response.Workspace = MakeWorkspaceRecord(*existing);
	response.bCreated = false;

	return SendResponse(session, request, response);
}

DepotResult<> HandleUpdateWorkspace(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const UpdateWorkspaceRequest update, DecodeRequest<UpdateWorkspaceRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotWorkspace existing, depot.FindWorkspace(update.Workspace.Name.View()));
	CR_TRY_ASSIGN(DepotWorkspaceSettings settings, MakeSettings(depot, update.Workspace));
	settings.Name = existing.Settings.Name;
	CR_TRY_ASSIGN(const DepotWorkspace updated, depot.UpdateWorkspace(existing.Id, session.GetUser(), settings));

	const Optional<SessionWorkspace>& bound = session.GetWorkspace();

	if (bound.HasValue() && bound->Id == updated.Id)
	{
		SessionWorkspace rebound = *bound;
		rebound.Stream = updated.Settings.Stream;
		rebound.StreamRoot = updated.StreamRoot;
		session.BindWorkspace(rebound);
	}

	UpdateWorkspaceResponse response;
	response.Workspace = MakeWorkspaceRecord(updated);

	return SendResponse(session, request, response);
}

DepotResult<> HandleDeleteWorkspace(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const DeleteWorkspaceRequest remove, DecodeRequest<DeleteWorkspaceRequest>(session, request));
	Depot& depot = session.GetDepot();
	DeleteWorkspaceResponse response;
	DepotResult<DepotWorkspace> existing = depot.FindWorkspace(remove.Name.View());

	if (!existing.has_value())
	{
		if (existing.error().Code() != EErrorCode::NotFound)
		{
			return std::move(existing.error());
		}

		return SendResponse(session, request, response);
	}

	CR_TRY_ASSIGN(const uint32 opened, depot.DeleteWorkspace(existing->Id, session.GetUser(), remove.bForce));

	const Optional<SessionWorkspace>& bound = session.GetWorkspace();

	if (bound.HasValue() && bound->Id == existing->Id)
	{
		session.UnbindWorkspace();
	}

	response.bDeleted = true;
	response.RevertedCount = opened;

	return SendResponse(session, request, response);
}

DepotResult<> HandleListWorkspaces(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ListWorkspacesRequest list, DecodeRequest<ListWorkspacesRequest>(session, request));
	Depot& depot = session.GetDepot();
	Optional<UserId> owner;
	ListWorkspacesResponse response;

	if (!list.OwnerName.IsEmpty())
	{
		DepotResult<DepotUser> user = depot.FindUser(list.OwnerName.View());

		if (!user.has_value())
		{
			if (user.error().Code() != EErrorCode::NotFound)
			{
				return std::move(user.error());
			}

			return SendResponse(session, request, response);
		}

		owner = user->Id;
	}

	CR_TRY_ASSIGN(const Array<DepotWorkspace> workspaces, depot.ListWorkspaces(owner));
	const String folded_stream = list.Stream.IsEmpty() ? String() : FoldPathCase(list.Stream.View());

	for (const DepotWorkspace& workspace : workspaces)
	{
		if (!folded_stream.IsEmpty() && FoldPathCase(workspace.StreamRoot.View()) != folded_stream)
		{
			continue;
		}

		if (response.Workspaces.Size() == kMaxWorkspaceRecordsPerFrame)
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Workspaces.Clear();
		}

		response.Workspaces.PushBack(MakeWorkspaceRecord(workspace));
	}

	return SendResponse(session, request, response);
}

} // namespace CR
