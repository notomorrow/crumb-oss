// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/PendingChangeMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR {

namespace {

DepotResult<> RequireNumbered(PendingChangeId change, StringView what)
{
	if (change == kDefaultPendingChange)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The default pending change can't be {}", what);
	}

	return {};
}

} // namespace

DepotResult<> HandleCreatePendingChange(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const CreatePendingChangeRequest create, DecodeRequest<CreatePendingChangeRequest>(session, request));

	if (create.CreateKey == UUID::Invalid())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A new pending change needs a create key, so a resend can't make two");
	}

	CR_TRY_ASSIGN(
		const DepotCreatedPendingChange created,
		session.GetDepot().CreatePendingChange(workspace->Id, session.GetUser(), create.Description.View(), create.CreateKey));

	CreatePendingChangeResponse response;
	response.Change = MakeWirePendingChangeRecord(created.Change);
	response.bCreated = created.bCreated;

	return SendResponse(session, request, response);
}

DepotResult<> HandleUpdatePendingChange(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const UpdatePendingChangeRequest update, DecodeRequest<UpdatePendingChangeRequest>(session, request));
	CR_TRY(RequireNumbered(update.Change, "updated"));
	CR_TRY_ASSIGN(
		const DepotPendingChange change,
		session.GetDepot().UpdatePendingChange(workspace->Id, session.GetUser(), update.Change, update.Description.View()));

	UpdatePendingChangeResponse response;
	response.Change = MakeWirePendingChangeRecord(change);

	return SendResponse(session, request, response);
}

DepotResult<> HandleDeletePendingChange(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const DeletePendingChangeRequest remove, DecodeRequest<DeletePendingChangeRequest>(session, request));
	CR_TRY(RequireNumbered(remove.Change, "deleted"));

	DeletePendingChangeResponse response;
	CR_TRY_ASSIGN(response.bDeleted, session.GetDepot().DeletePendingChange(workspace->Id, session.GetUser(), remove.Change));

	return SendResponse(session, request, response);
}

DepotResult<> HandleListPendingChanges(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const ListPendingChangesRequest list, DecodeRequest<ListPendingChangesRequest>(session, request));

	Optional<WorkspaceId> only_workspace;
	Optional<StreamId> only_stream;

	if (list.bAllWorkspaces)
	{
		only_stream = workspace->Stream;
	}
	else
	{
		only_workspace = workspace->Id;
	}

	CR_TRY_ASSIGN(const Array<DepotPendingChange> changes, session.GetDepot().ListPendingChanges(only_workspace, only_stream));

	ListPendingChangesResponse response;

	for (const DepotPendingChange& change : changes)
	{
		if (response.Changes.Size() == kMaxPendingChangeRecordsPerFrame)
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Changes.Clear();
		}

		response.Changes.PushBack(MakeWirePendingChangeRecord(change));
	}

	return SendResponse(session, request, response);
}

} // namespace CR
