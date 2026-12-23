// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

using namespace CR;

namespace {


String ParseError(StringView text)
{
	Result<WorkspaceConfig> config = WorkspaceConfig::Parse(text, "Workspace.cdf");

	return config ? String() : String(config.error().Message());
}

} // namespace

TEST_CASE("WorkspaceConfig: the design's example reads, and every field round-trips")
{
	Result<WorkspaceConfig> example = WorkspaceConfig::Parse(
		R"(Workspace {
	Server = "crumb.example.net:2786"
	Name = "ethan-mac-main"
	Stream = "//Game/Main"
	View = [
		"..."
		"-Content/Cinematics/..."
	]
	LineEndings = "Native"
}
)",
		"Workspace.cdf");

	REQUIRE(example.has_value());
	CHECK(example->Server == "crumb.example.net:2786");
	CHECK(example->Name == "ethan-mac-main");
	CHECK(example->Stream == "//Game/Main");
	REQUIRE(example->View.Lines().Size() == 2);
	CHECK(example->View.Includes("Source/Main.cpp"));
	CHECK_FALSE(example->View.Includes("Content/Cinematics/Intro.mov"));
	CHECK(example->LineEndings == ELineEndings::Native);
	CHECK(example->TransferConnections == WorkspaceConfig::kDefaultTransferConnections);
	CHECK(example->CacheMaxSize == WorkspaceConfig::kDefaultCacheMaxSize);

	WorkspaceConfig config = MakeTestConfig(ELineEndings::CRLF);
	config.Server = "host \"quoted\":1";
	REQUIRE(config.View.AddLine("-Content/Raw/...").has_value());
	config.TransferConnections = 3;
	config.CacheMaxSize = 123456789;
	const String text = config.ToText();
	CHECK(text.View().Contains(StringView("Transfer")));
	CHECK(text.View().Contains(StringView("Cache")));

	Result<WorkspaceConfig> read = WorkspaceConfig::Parse(text.View(), "Workspace.cdf");
	REQUIRE(read.has_value());
	CHECK(read->Server == config.Server);
	CHECK(read->Name == config.Name);
	CHECK(read->Stream == config.Stream);
	REQUIRE(read->View.Lines().Size() == 2);
	CHECK(read->View.FormatLine(1) == "-Content/Raw/...");
	CHECK(read->LineEndings == ELineEndings::CRLF);
	CHECK(read->TransferConnections == 3);
	CHECK(read->CacheMaxSize == 123456789);
	CHECK(read->ToText() == text);

	const String defaults = MakeTestConfig().ToText();
	CHECK_FALSE(defaults.View().Contains(StringView("Transfer")));
	CHECK_FALSE(defaults.View().Contains(StringView("Cache")));

	const TempPath folder("WorkspaceConfigSave", true);
	const String path = folder.Sub("Workspace.cdf");
	REQUIRE(config.Save(path.View()).has_value());
	Result<WorkspaceConfig> loaded = WorkspaceConfig::Load(path.View());
	REQUIRE(loaded.has_value());
	CHECK(loaded->ToText() == text);
}

TEST_CASE("WorkspaceConfig: a missing View is everything, and settings groups read")
{
	Result<WorkspaceConfig> config = WorkspaceConfig::Parse(
		"Workspace {\n Server = \"s:1\"\n Name = \"w\"\n Stream = \"//D/S\"\n Transfer = { Connections = 2 }\n"
		" Cache = { MaxSize = 1024 }\n LineEndings = \"crlf\"\n}\n",
		"Workspace.cdf");

	REQUIRE(config.has_value());
	CHECK(config->View.Includes("Any/Path.txt"));
	CHECK(config->TransferConnections == 2);
	CHECK(config->CacheMaxSize == 1024);
	CHECK(config->LineEndings == ELineEndings::CRLF);
}

TEST_CASE("WorkspaceConfig: errors name the file and the line")
{
	const String syntax = ParseError("Workspace {\n Server = \"s:1\"\n Name = = \"w\"\n}\n");
	CHECK(syntax.View().StartsWith("Workspace.cdf:3:"));

	const String unknown =
		ParseError("Workspace {\n Server = \"s:1\"\n Name = \"w\"\n Stream = \"//D/S\"\n Colour = \"red\"\n}\n");
	CHECK(unknown.View().StartsWith("Workspace.cdf:5:"));
	CHECK(unknown.View().Contains(StringView("Colour")));

	const String bad_group = ParseError(
		"Workspace {\n Server = \"s:1\"\n Name = \"w\"\n Stream = \"//D/S\"\n Transfer = {\n  Connections = 0\n }\n}\n");
	CHECK(bad_group.View().StartsWith("Workspace.cdf:6:"));

	const String bad_view = ParseError(
		"Workspace {\n Server = \"s:1\"\n Name = \"w\"\n Stream = \"//D/S\"\n View = [\n  \"...\"\n  \"//No/...\"\n ]\n}\n");
	CHECK(bad_view.View().StartsWith("Workspace.cdf:7:"));

	const String bad_endings = ParseError(
		"Workspace {\n Server = \"s:1\"\n Name = \"w\"\n Stream = \"//D/S\"\n LineEndings = \"CR\"\n}\n");
	CHECK(bad_endings.View().StartsWith("Workspace.cdf:5:"));

	const String bad_stream = ParseError("Workspace {\n Server = \"s:1\"\n Name = \"w\"\n Stream = \"//D\"\n}\n");
	CHECK(bad_stream.View().StartsWith("Workspace.cdf:"));
	CHECK(bad_stream.View().Contains(StringView("//D")));

	CHECK_FALSE(ParseError("Other { }\n").IsEmpty());
	CHECK_FALSE(ParseError("").IsEmpty());
	CHECK_FALSE(ParseError("Workspace {\n Name = \"w\"\n Stream = \"//D/S\"\n}\n").IsEmpty());

	const TempPath missing("WorkspaceConfigMissing", true);
	CHECK_FALSE(WorkspaceConfig::Load(missing.Sub("Workspace.cdf").View()).has_value());
}
