// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Cli/PancakeApplet.hpp>
#include <Crumb/Cli/PancakeOutput.hpp>

using namespace CR;
using namespace CR::Cli;

namespace {

PancakeRecord MakePancake()
{
	PancakeRecord pancake;
	pancake.Stack = "beans";
	pancake.Stream = "//beans/Main";
	pancake.Number = 7;
	pancake.Version = "1.4.0";
	pancake.Change = ChangeId(1180);
	pancake.UserName = "sam";
	pancake.Time = 1'781'186'400;
	pancake.Notes = "Faster start\n\n\"Quoted\" detail";

	return pancake;
}

} // namespace

TEST_CASE("The pancake command finds its applet by name")
{
	CHECK(FindApplet("pancake") == &GetAppletInfo<PancakeApplet>());
}

TEST_CASE("Pancakes and stacks print on one line")
{
	CHECK(FormatOutputLine(DescribePancake(MakePancake(), "update")) == "update beans@1.4.0 change 1180 by sam on 2026-06-11 14:00:00: Faster start\n");

	PancakeRecord quiet = MakePancake();
	quiet.Notes = "";
	CHECK(FormatOutputLine(DescribePancake(quiet, "pancake")) == "pancake beans@1.4.0 change 1180 by sam on 2026-06-11 14:00:00\n");

	StackRecord stack;
	stack.Name = "beans";
	stack.Stream = "//beans/Main";
	CHECK(FormatOutputLine(DescribeStack(stack, "stack")) == "stack beans //beans/Main with no pancakes\n");
	stack.TopVersion = "1.4.0";
	stack.TopChange = ChangeId(1180);
	CHECK(FormatOutputLine(DescribeStack(stack, "stack")) == "stack beans //beans/Main at 1.4.0, change 1180\n");
}

TEST_CASE("A pancake's JSON holds what a program needs to offer an update")
{
	const String text = FormatPancakeJson(MakePancake(), "update", "1.3.0");
	CHECK(text.View().EndsWith("}\n"));
	const Result<JSONValue> parsed = ParseJSON(text.View().Trimmed());
	REQUIRE(parsed.has_value());
	const JSONObject& object = parsed->AsObject();
	CHECK(object.Find("state")->ToString() == "update");
	CHECK(object.Find("stack")->ToString() == "beans");
	CHECK(object.Find("version")->ToString() == "1.4.0");
	CHECK(object.Find("installed")->ToString() == "1.3.0");
	CHECK(object.Find("change")->ToString() == "1180");
	CHECK(object.Find("notes")->ToString() == "Faster start\n\n\"Quoted\" detail");
	CHECK(text.View().Contains("\"withdrawn\":false"));

	CHECK(FormatPancakeProgress(EPancakeProgress::Output, "[1/9] Building", false) == "[1/9] Building\n");
	CHECK(FormatPancakeProgress(EPancakeProgress::Fetch, "//glue/Main@1180", false) == "fetching //glue/Main@1180\n");
}
