// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/StreamMessages.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerPermissions.hpp>

namespace CR {

namespace {

StreamRecord MakeStreamRecord(const DepotStream& stream, const HashMap<StreamId, String>& roots)
{
	StreamRecord record;
	record.Stream = stream.Id;
	record.Root = stream.Root;
	record.Name = stream.Name;
	record.CreatedChange = stream.CreatedChange;
	record.bClosed = stream.State == EStreamState::Closed;

	if (stream.Root.View().StartsWith("//"))
	{
		const StringView rest = stream.Root.View().Substring(2);
		const size_t slash = rest.Find('/');

		if (slash != kInvalidIndex)
		{
			record.DepotName = rest.Substring(0, slash);
		}
	}

	if (stream.Parent != StreamId(0))
	{
		if (auto found = roots.Find(stream.Parent); found != roots.end())
		{
			record.ParentRoot = found->Value;
		}
	}

	return record;
}

} // namespace

DepotResult<> HandleCreateStream(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const CreateStreamRequest create, DecodeRequest<CreateStreamRequest>(session, request));
	CR_TRY(CheckPathAccess(session, create.ParentRoot.View(), StringView(), EPathAccess::Read));
	CR_TRY(CheckPathAccess(session, create.Root.View(), StringView(), EPathAccess::Write));

	Depot& depot = session.GetDepot();
	Optional<ChangeId> at_change;

	if (create.AtChange != kHeadChange)
	{
		at_change = create.AtChange;
	}

	CR_TRY_ASSIGN(
		const DepotCreatedStream created,
		depot.CreateStream(
			session.GetUser(),
			create.Root.View(),
			create.ParentRoot.View(),
			at_change,
			create.Description.View()));

	HashMap<StreamId, String> roots;
	roots.Insert(created.Stream.Parent, create.ParentRoot);

	CreateStreamResponse response;
	response.Stream = MakeStreamRecord(created.Stream, roots);
	response.Change = created.Change;
	response.FileCount = created.FileCount;

	return SendResponse(session, request, response);
}

DepotResult<> HandleListStreams(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ListStreamsRequest list, DecodeRequest<ListStreamsRequest>(session, request));
	Depot& depot = session.GetDepot();
	Optional<DepotId> depot_filter;

	if (!list.DepotName.IsEmpty())
	{
		CR_TRY_ASSIGN(const Array<DepotRecord> depots, depot.ListDepots());
		const String folded = FoldPathCase(list.DepotName.View());

		for (const DepotRecord& record : depots)
		{
			if (FoldPathCase(record.Name.View()) == folded)
			{
				depot_filter = record.Id;
				break;
			}
		}

		if (!depot_filter.HasValue())
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no depot {}", list.DepotName);
		}
	}

	CR_TRY_ASSIGN(const Array<DepotStream> streams, depot.ListStreams(depot_filter));
	HashMap<StreamId, String> roots;

	for (const DepotStream& stream : streams)
	{
		roots.Insert(stream.Id, stream.Root);
	}

	ListStreamsResponse response;

	for (const DepotStream& stream : streams)
	{
		if (!list.bIncludeClosed && stream.State == EStreamState::Closed)
		{
			continue;
		}

		response.Streams.PushBack(MakeStreamRecord(stream, roots));
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleCloseStream(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const CloseStreamRequest close, DecodeRequest<CloseStreamRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const bool is_admin, depot.IsAdministrator(session.GetUser()));

	if (!is_admin)
	{
		return CR_MAKE_DEPOT_ERROR(PermissionDenied, "Only an administrator can close a stream");
	}

	CR_TRY_ASSIGN(const DepotStream closed, depot.CloseStream(close.Root.View()));
	HashMap<StreamId, String> roots;

	if (closed.Parent != StreamId(0))
	{
		DepotResult<DepotStream> parent = depot.GetStream(closed.Parent);

		if (parent.has_value())
		{
			roots.Insert(parent->Id, parent->Root);
		}
	}

	CloseStreamResponse response;
	response.Stream = MakeStreamRecord(closed, roots);

	return SendResponse(session, request, response);
}

} // namespace CR
