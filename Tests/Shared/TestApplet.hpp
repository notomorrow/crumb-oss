// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>
#include <Core/Containers/String.hpp>

namespace CR {


class TestApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(TestApplet)


extern String gTestAppletLastGreeting;
extern int32 gTestAppletRuns;

} // namespace CR
