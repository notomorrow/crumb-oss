// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

struct InstalledPancake
{
	static constexpr StringView kFileName = ".pancake";

	String Server;
	String Stack;
	String Version;
	uint32 Number = 0;
	ChangeId Change = {};
	String Run;
	Array<String> Files;

	static Result<InstalledPancake> Parse(StringView text, StringView file_name = kFileName);

	static Result<Optional<InstalledPancake>> Load(StringView folder);

	String ToText() const;

	Result<> Save(StringView folder) const;

	bool IsSamePancake(const InstalledPancake& other) const;
};

} // namespace CR
