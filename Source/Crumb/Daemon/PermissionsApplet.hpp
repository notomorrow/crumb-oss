// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>

namespace CR {

class PermissionsTable;

namespace Daemon {

class PermissionsApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(PermissionsApplet)

Result<PermissionsTable> ParsePermissionsText(StringView text, StringView file_name);

String FormatPermissionsText(const PermissionsTable& permissions);

} // namespace Daemon

} // namespace CR
