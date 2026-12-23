// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>

namespace CR::Cli {


class SubmitApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(SubmitApplet)

} // namespace CR::Cli
