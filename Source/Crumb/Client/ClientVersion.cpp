// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/ClientVersion.hpp>

#include <Crumb/Common/CrumbVersion.hpp>

namespace CR {

String DescribeClient()
{
	return FormatVersionLine("crumb");
}

} // namespace CR
