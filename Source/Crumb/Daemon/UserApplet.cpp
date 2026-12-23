// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/UserApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>

namespace CR::Daemon {

namespace {

constexpr StringView kUserUsage =
	"user create <name> -Root <folder>, user token <name> -Root <folder>, or user disable <name> -Root <folder>";

Arg<String> gArgUserRoot("UserApplet.Root", "", "The server root whose database to change");

} // namespace

Result<void> UserApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(2, kUserUsage));
	CR_TRY_ASSIGN(const StringView action, GetPositionalWord(0, kUserUsage));
	const bool create = EqualsIgnoreAsciiCase(action, "create");
	const bool disable = EqualsIgnoreAsciiCase(action, "disable");

	if (!create && !disable && !EqualsIgnoreAsciiCase(action, "token"))
	{
		return CR_MAKE_ERROR("crumbd user has no action {}. Usage: crumbd {}", action, kUserUsage);
	}

	CR_TRY_ASSIGN(const StringView name, GetPositionalWord(1, kUserUsage));

	Depot depot;
	CR_TRY(OpenRootDepot(depot, gArgUserRoot.Get().View(), Format("user {}", action).View()));

	if (disable)
	{
		CR_TRY_ASSIGN(const DepotUser user, depot.FindUser(name));
		CR_TRY(depot.DisableUser(user.Id));
		depot.Close();

		return File::StandardOutput().Write(
			Format("Disabled the user {}. Their logins and tokens are refused from now on.\n", user.Name).View());
	}

	if (create)
	{
		CR_TRY(depot.CreateUser(name, ""));
		depot.Close();

		return File::StandardOutput().Write(
			Format("Made the user {}. Issue a token with crumbd user token {}.\n", name, name).View());
	}

	CR_TRY_ASSIGN(const String token, IssueUserToken(depot, name));
	depot.Close();

	return File::StandardOutput().Write(Format("{}\n", token).View());
}

CR_DEFINE_APPLET(UserApplet)

} // namespace CR::Daemon
