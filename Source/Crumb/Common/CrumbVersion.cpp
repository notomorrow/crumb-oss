// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/CrumbVersion.hpp>

#include <Core/Format.hpp>

namespace CR {

String FormatVersionLine(StringView program_name)
{
	return Format("{} {} (protocol {})", program_name, kCrumbVersion, kProtocolVersion);
}

} // namespace CR
