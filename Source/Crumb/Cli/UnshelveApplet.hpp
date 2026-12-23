// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>

namespace CR::Cli {

class UnshelveApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(UnshelveApplet)

} // namespace CR::Cli
