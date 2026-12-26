// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/ResolveMessages.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerPermissions.hpp>

namespace CR {

DepotResult<> HandleScheduleResolve(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const ScheduleResolveRequest schedule, DecodeRequest<ScheduleResolveRequest>(session, request));

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const String folded_root = FoldPathCase(workspace->StreamRoot.View());

	Array<DepotScheduleResolveEntry> entries;
	entries.Reserve(schedule.Files.Size());

	for (const ScheduleResolveEntry& entry : schedule.Files)
	{
		CR_TRY(permissions.CheckWithFoldedRoot(
			workspace->StreamRoot.View(),
			folded_root.View(),
			entry.StreamPath.View(),
			EPathAccess::Write));
		entries.PushBack(DepotScheduleResolveEntry{entry.StreamPath, entry.HaveChange});
	}

	CR_TRY_ASSIGN(
		const Array<DepotOpenedFile> marked,
		session.GetDepot().MarkNeedsResolve(workspace->Id, session.GetUser(), entries));

	ScheduleResolveResponse response;
	response.Files.Reserve(marked.Size());

	for (const DepotOpenedFile& file : marked)
	{
		response.Files.PushBack(MakeWireOpenedRecord(file, session));
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleRecordResolve(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const RecordResolveRequest record, DecodeRequest<RecordResolveRequest>(session, request));

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const String folded_root = FoldPathCase(workspace->StreamRoot.View());

	Array<DepotResolveEntry> entries;
	entries.Reserve(record.Files.Size());

	for (const ResolveFileEntry& entry : record.Files)
	{
		CR_TRY(permissions.CheckWithFoldedRoot(
			workspace->StreamRoot.View(),
			folded_root.View(),
			entry.StreamPath.View(),
			EPathAccess::Write));

		if (entry.How == EResolveType::None)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The resolve of {} says how it was settled", entry.StreamPath)
			    .WithPaths(Array<String>(1, entry.StreamPath));
		}

		DepotResolveEntry& depot_entry = entries.EmplaceBack();
		depot_entry.Path = entry.StreamPath;
		depot_entry.NewBase = entry.NewBase;
		depot_entry.How = static_cast<EDepotResolveHow>(static_cast<uint8>(entry.How));
	}

	CR_TRY_ASSIGN(const Array<DepotOpenedFile> resolved, session.GetDepot().RecordResolves(workspace->Id, session.GetUser(), entries));

	if (resolved.Size() != record.Files.Size())
	{
		return CR_MAKE_DEPOT_ERROR(Internal, "{} resolves were recorded and {} came back", record.Files.Size(), resolved.Size());
	}

	RecordResolveResponse response;
	response.Files.Reserve(resolved.Size());

	for (const DepotOpenedFile& file : resolved)
	{
		response.Files.PushBack(MakeWireOpenedRecord(file, session));
	}

	return SendResponse(session, request, response);
}

} // namespace CR
