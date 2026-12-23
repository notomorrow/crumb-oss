// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/InitApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Session/Server.hpp>

namespace CR::Daemon {

namespace {

Arg<String> gArgInitRoot("InitApplet.Root", "", "The folder to make the server root in");
Arg<String> gArgInitAdmin("InitApplet.Admin", "admin", "The administrator's user name");

} // namespace

Result<void> InitApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "init -Root <folder> [-Admin <name>]"));

	if (gArgInitRoot.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd init needs -Root <folder>");
	}

	CR_TRY_ASSIGN(const ServerRootInfo info, InitServerRoot(gArgInitRoot.Get().View(), gArgInitAdmin.Get().View()));

	return File::StandardOutput().Write(
		Format(
			"Made the server root {} with server id {}.\n"
			"The administrator {} logs in with this token, shown only now:\n{}\n",
			gArgInitRoot.Get(),
			info.ServerId,
			info.AdminName,
			info.AdminToken)
			.View());
}

CR_DEFINE_APPLET(InitApplet)

} // namespace CR::Daemon
