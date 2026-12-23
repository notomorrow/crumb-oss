// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>
#include <Core/Result.hpp>

namespace CR::Daemon {

class VerifyApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(VerifyApplet)

} // namespace CR::Daemon
