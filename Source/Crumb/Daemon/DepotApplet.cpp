// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/DepotApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR::Daemon {

namespace {

constexpr StringView kDepotUsage = "depot create <name> -Root <folder>";

Arg<String> gArgDepotRoot("DepotApplet.Root", "", "The server root whose database to change");

} // namespace

Result<void> DepotApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(2, kDepotUsage));
	CR_TRY_ASSIGN(const StringView action, GetPositionalWord(0, kDepotUsage));

	if (!EqualsIgnoreAsciiCase(action, "create"))
	{
		return CR_MAKE_ERROR("crumbd depot has no action {}. Usage: crumbd {}", action, kDepotUsage);
	}

	CR_TRY_ASSIGN(const StringView name, GetPositionalWord(1, kDepotUsage));

	Depot depot;
	CR_TRY(OpenRootDepot(depot, gArgDepotRoot.Get().View(), "depot create"));
	CR_TRY_ASSIGN(const DepotRecord record, depot.CreateDepot(name));
	CR_TRY_ASSIGN(const DepotStream main, depot.GetStream(record.MainStream));
	depot.Close();

	return File::StandardOutput().Write(Format("Made the depot {} with its stream {}.\n", record.Name, main.Root).View());
}

CR_DEFINE_APPLET(DepotApplet)

} // namespace CR::Daemon
