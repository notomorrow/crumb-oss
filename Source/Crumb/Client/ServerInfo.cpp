// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/ServerInfo.hpp>

#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>
#include <Crumb/Common/Protocol/AdminMessages.hpp>

namespace CR {

ClientResult<ServerInfo> GetServerInfo(Connection& connection)
{
	GetServerInfoRequest request;
	CR_TRY_ASSIGN(GetServerInfoResponse response, connection.Request<GetServerInfoResponse>(request));

	ServerInfo info;
	info.ServerId = response.ServerId;
	info.CrumbVersion = std::move(response.CrumbVersion);
	info.ProtocolVersion = response.ProtocolVersion;
	info.ServerTime = response.ServerTime;
	info.LatestChange = response.LatestChange;
	info.UserName = std::move(response.UserName);
	info.WorkspaceName = std::move(response.WorkspaceName);
	info.Streams = std::move(response.Streams);
	info.Depots = GroupStreamsByDepot(Span<const String>(info.Streams.Data(), info.Streams.Size()));

	return info;
}

Array<DepotStreams> GroupStreamsByDepot(Span<const String> stream_roots)
{
	Array<DepotStreams> depots;

	for (const String& root : stream_roots)
	{
		if (!ValidateStreamRoot(root.View()))
		{
			continue;
		}

		const StringView rest = root.View().Substring(2);
		const StringView depot_name = rest.Substring(0, rest.Find('/'));
		DepotStreams* depot = nullptr;

		for (DepotStreams& existing : depots)
		{
			if (EqualsIgnoreAsciiCase(existing.Name.View(), depot_name))
			{
				depot = &existing;
				break;
			}
		}

		if (depot == nullptr)
		{
			depot = &depots.EmplaceBack();
			depot->Name = depot_name;
		}

		depot->Streams.PushBack(root);
	}

	return depots;
}

} // namespace CR
