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

struct PancakeNeed
{
	String Folder;
	String Stream;
	Optional<ChangeId> Change;
};

struct PancakeBuildRecipe
{
	Array<String> Steps;
	String Output;
	String Run;
};

struct PancakeRecipe
{
	static constexpr StringView kFileName = "Pancake.cdf";

	Array<PancakeNeed> Needs;
	Optional<PancakeBuildRecipe> Build;
	Optional<PancakeBuildRecipe> Windows;
	Optional<PancakeBuildRecipe> Linux;
	Optional<PancakeBuildRecipe> MacOS;

	static Result<PancakeRecipe> Parse(StringView text, StringView file_name = kFileName);
	static Result<PancakeRecipe> Load(StringView path);

	Result<PancakeBuildRecipe> GetForThisPlatform() const;
};

} // namespace CR
