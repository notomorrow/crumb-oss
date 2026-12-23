// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

class Connection;




struct DepotStreams
{
	String Name;
	Array<String> Streams;
};











struct ServerInfo
{
	UUID ServerId = UUID::Invalid();
	String CrumbVersion;
	uint32 ProtocolVersion = 0;
	uint64 ServerTime = 0;
	ChangeId LatestChange = {};
	String UserName;
	String WorkspaceName;
	Array<String> Streams;
	Array<DepotStreams> Depots;
};


ClientResult<ServerInfo> GetServerInfo(Connection& connection);



Array<DepotStreams> GroupStreamsByDepot(Span<const String> stream_roots);

} // namespace CR
