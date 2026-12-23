// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/ServerRoot.hpp>

#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/Server.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

String GetServerChunksFolder(StringView root)
{
	return JoinPath(root, kServerChunksFolder);
}

Result<String> IssueUserToken(Depot& depot, StringView user_name)
{
	CR_TRY_ASSIGN(const DepotUser user, depot.FindUser(user_name));

	if (user.State != EUserState::Active)
	{
		return CR_MAKE_ERROR("The user {} is disabled, so no token can be issued", user.Name);
	}

	CR_TRY_ASSIGN(IssuedToken token, depot.IssueToken(user.Id, Depot::NowSeconds() + kIssuedTokenSeconds));

	return std::move(token.Text);
}

Result<ServerRootInfo> InitServerRoot(StringView root, StringView admin_name)
{
	Depot depot;
	CR_TRY_ASSIGN(const DepotInitInfo info, depot.Init(root, admin_name, ""));

	ChunkStore store;
	CR_TRY(store.Open(GetServerChunksFolder(root).View()));
	store.Close();

	ServerRootInfo root_info;
	root_info.ServerId = info.ServerId;
	CR_TRY_ASSIGN(const DepotUser admin, depot.GetUser(info.Admin));
	root_info.AdminName = admin.Name;
	CR_TRY_ASSIGN(root_info.AdminToken, IssueUserToken(depot, admin.Name.View()));
	depot.Close();

	return root_info;
}

} // namespace CR
