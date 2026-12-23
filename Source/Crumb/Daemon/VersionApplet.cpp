// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/VersionApplet.hpp>

#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Server/ServerVersion.hpp>

namespace CR::Daemon {

Result<void> VersionApplet::Run()
{
	return File::StandardOutput().Write(Format("{}\n", DescribeServer()).View());
}

CR_DEFINE_APPLET(VersionApplet)

} // namespace CR::Daemon
