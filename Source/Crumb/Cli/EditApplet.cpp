// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/EditApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CheckoutApplet.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgEditChange("Edit.Change", "default", "The pending change to open the files in, p31 or default");
Arg<bool> gArgEditSync("Edit.Sync", false, "Syncs exclusive files that are behind head before opening them");

} // namespace

Result<void> EditApplet::Run()
{
	return RunCheckoutCommand(gArgEditChange.Get().View(), gArgEditSync.Get(), GetTaskSystem(), "edit");
}

CR_DEFINE_APPLET(EditApplet)

} // namespace CR::Cli
