// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/ServerPermissions.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerSession.hpp>

namespace CR {

namespace {

EPermissionLevel RequiredLevel(EPathAccess access)
{
	return access == EPathAccess::Write ? EPermissionLevel::Write : EPermissionLevel::Read;
}

String FoldDepotPath(StringView stream_root, StringView stream_path)
{
	if (stream_path.IsEmpty())
	{
		return FoldPathCase(stream_root);
	}

	return FoldPathCase(Format("{}/{}", stream_root, stream_path).View());
}

} // namespace

DepotResult<SessionPermissions> SessionPermissions::Load(const ServerSession& session)
{
	SessionPermissions permissions;
	CR_TRY_ASSIGN(permissions.mTable, session.GetDepot().GetPermissions());
	permissions.mUserName = String(session.GetUserName());
	permissions.mFoldedUser = FoldPathCase(session.GetUserName());

	return permissions;
}

DepotResult<> SessionPermissions::Check(StringView stream_root, StringView stream_path, EPathAccess access) const
{
	const String folded_path = FoldDepotPath(stream_root, stream_path);
	const EPermissionLevel level = mTable.GetLevelFolded(mFoldedUser.View(), folded_path.View());

	if (level >= RequiredLevel(access))
	{
		return {};
	}

	const StringView verb = access == EPathAccess::Write ? StringView("write") : StringView("read");

	return CR_MAKE_DEPOT_ERROR(
		PermissionDenied,
		"{} does not have {} permission on {}/{}",
		mUserName,
		verb,
		stream_root,
		stream_path);
}

bool SessionPermissions::MayList(StringView stream_root, StringView stream_path) const
{
	return Check(stream_root, stream_path, EPathAccess::Read).has_value();
}

bool SessionPermissions::HasUnrestrictedRead(StringView stream_root) const
{
	const String folded_stream = FoldPathCase(Format("{}/...", stream_root).View());

	if (mTable.GetLevelFolded(mFoldedUser.View(), folded_stream.View()) < EPermissionLevel::Read)
	{
		return false;
	}

	for (const PermissionRow& row : mTable.Rows())
	{
		if (row.bIsGroup)
		{
			continue;
		}

		const bool applies = row.Subject.View() == "*" || row.FoldedSubject.View() == mFoldedUser.View();

		if (applies && row.Level < EPermissionLevel::Read)
		{
			return false;
		}
	}

	return true;
}

DepotResult<> CheckPathAccess(
	const ServerSession& session,
	StringView stream_root,
	StringView stream_path,
	EPathAccess access)
{
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	return permissions.Check(stream_root, stream_path, access);
}

bool MayList(const ServerSession& session, StringView stream_root, StringView stream_path)
{
	DepotResult<SessionPermissions> permissions = SessionPermissions::Load(session);

	return permissions.has_value() && permissions->MayList(stream_root, stream_path);
}

} // namespace CR
