// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/ServerVersion.hpp>

#include <Crumb/Common/CrumbVersion.hpp>

namespace CR {

String DescribeServer()
{
	return FormatVersionLine("crumbd");
}

} // namespace CR
