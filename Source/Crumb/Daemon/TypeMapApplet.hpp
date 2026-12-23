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

class TypeMap;

namespace Daemon {

class TypeMapApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(TypeMapApplet)

Result<TypeMap> ParseTypeMapText(StringView text, StringView file_name);

String FormatTypeMapText(const TypeMap& type_map);

} // namespace Daemon

} // namespace CR
