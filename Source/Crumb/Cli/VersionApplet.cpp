// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/VersionApplet.hpp>

#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Client/ClientVersion.hpp>

namespace CR::Cli {

Result<void> VersionApplet::Run()
{
	return File::StandardOutput().Write(Format("{}\n", DescribeClient()).View());
}

CR_DEFINE_APPLET(VersionApplet)

} // namespace CR::Cli
