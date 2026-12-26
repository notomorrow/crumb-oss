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

String JoinFoldedDepotPath(StringView folded_stream_root, StringView folded_stream_path)
{
	if (folded_stream_path.IsEmpty())
	{
		return String(folded_stream_root);
	}

	String out;
	out.Reserve(folded_stream_root.Size() + 1 + folded_stream_path.Size());
	out.Append(folded_stream_root);
	out.Append('/');
	out.Append(folded_stream_path);

	return out;
}

String FoldDepotPath(StringView stream_root, StringView stream_path)
{
	const String folded_root = FoldPathCase(stream_root);

	if (stream_path.IsEmpty())
	{
		return folded_root;
	}

	return JoinFoldedDepotPath(folded_root.View(), FoldPathCase(stream_path).View());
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
	return CheckWithFoldedRoot(stream_root, FoldPathCase(stream_root).View(), stream_path, access);
}

DepotResult<> SessionPermissions::CheckWithFoldedRoot(
	StringView stream_root,
	StringView folded_stream_root,
	StringView stream_path,
	EPathAccess access) const
{
	const String folded_path = stream_path.IsEmpty()
	                               ? String(folded_stream_root)
	                               : JoinFoldedDepotPath(folded_stream_root, FoldPathCase(stream_path).View());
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
	const String folded_path = FoldDepotPath(stream_root, stream_path);

	return mTable.GetLevelFolded(mFoldedUser.View(), folded_path.View()) >= EPermissionLevel::Read;
}

bool SessionPermissions::MayListWithFoldedRoot(StringView folded_stream_root, StringView stream_path) const
{
	const String folded_path = stream_path.IsEmpty()
	                               ? String(folded_stream_root)
	                               : JoinFoldedDepotPath(folded_stream_root, FoldPathCase(stream_path).View());

	return mTable.GetLevelFolded(mFoldedUser.View(), folded_path.View()) >= EPermissionLevel::Read;
}

bool SessionPermissions::MayListFolded(StringView folded_stream_root, StringView folded_stream_path) const
{
	const String folded_path = JoinFoldedDepotPath(folded_stream_root, folded_stream_path);

	return mTable.GetLevelFolded(mFoldedUser.View(), folded_path.View()) >= EPermissionLevel::Read;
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
