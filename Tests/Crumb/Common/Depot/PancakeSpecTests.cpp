// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Depot/PancakeSpec.hpp>

using namespace CR;

TEST_CASE("PancakeSpec: a stack alone names its top, and stack@version one pancake")
{
	const Result<PancakeSpec> top = PancakeSpec::Parse("beans");
	REQUIRE(top.has_value());
	CHECK(top->Stack == "beans");
	CHECK(top->Version.IsEmpty());
	CHECK(top->ToString() == "beans");

	const Result<PancakeSpec> one = PancakeSpec::Parse("beans-nightly@1.4.0-rc.1+win");
	REQUIRE(one.has_value());
	CHECK(one->Stack == "beans-nightly");
	CHECK(one->Version == "1.4.0-rc.1+win");
	CHECK(one->ToString() == "beans-nightly@1.4.0-rc.1+win");
}

TEST_CASE("PancakeSpec: names that aren't safe in a path or a command are refused")
{
	const char* refused[] = {
		"",
		"@1.0",
		"beans@",
		"beans@1@2",
		"../beans",
		"be ans",
		"beans/x",
		"-beans",
		".beans",
		"beans@-Force",
		"beans@..",
		"beans@1.0/x",
		"beans@1.0;x",
		"beans@%PATH%",
		"beans.",
		"con",
		"beans@nul",
		("b\xC3\xA9" "ans")};

	for (const char* text : refused)
	{
		CHECK_MESSAGE(!PancakeSpec::Parse(text).has_value(), text);
	}

	String longest;
	longest.Resize(kMaxPancakeNameSize, 'a');
	CHECK(ValidateStackName(longest.View()).has_value());
	longest.PushBack('a');
	CHECK_FALSE(ValidateStackName(longest.View()).has_value());
	CHECK_FALSE(ValidatePancakeVersion(longest.View()).has_value());
}
