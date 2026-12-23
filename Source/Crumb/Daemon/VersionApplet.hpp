// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>

namespace CR::Daemon {

class VersionApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(VersionApplet)

} // namespace CR::Daemon
