// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/Permissions.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>

namespace CR {

class ServerSession;




CR_DECLARE_ENUM_TYPED(EPathAccess, uint8, Read = 0, Write = 1);



class SessionPermissions
{
public:
	
	static DepotResult<SessionPermissions> Load(const ServerSession& session);

	
	DepotResult<> Check(StringView stream_root, StringView stream_path, EPathAccess access) const;

	DepotResult<> CheckWithFoldedRoot(
		StringView stream_root,
		StringView folded_stream_root,
		StringView stream_path,
		EPathAccess access) const;

	bool MayList(StringView stream_root, StringView stream_path) const;

	bool MayListWithFoldedRoot(StringView folded_stream_root, StringView stream_path) const;

	bool MayListFolded(StringView folded_stream_root, StringView folded_stream_path) const;

	bool HasUnrestrictedRead(StringView stream_root) const;

private:
	PermissionsTable mTable;
	String mUserName;
	String mFoldedUser;
};





DepotResult<> CheckPathAccess(
	const ServerSession& session,
	StringView stream_root,
	StringView stream_path,
	EPathAccess access);


bool MayList(const ServerSession& session, StringView stream_root, StringView stream_path);

} // namespace CR
