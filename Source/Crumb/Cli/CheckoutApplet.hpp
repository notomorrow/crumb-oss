// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>
#include <Core/Containers/StringView.hpp>

namespace CR {
class TaskSystem;
}

namespace CR::Cli {

class CheckoutApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(CheckoutApplet)

Result<void> RunCheckoutCommand(StringView change_text, bool sync_first, TaskSystem* tasks, StringView command_name = "checkout");

} // namespace CR::Cli
