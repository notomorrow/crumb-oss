// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

using namespace CR;

TEST_CASE("A depot path gives its depot, stream, stream path and file name")
{
	Result<DepotPath> path = DepotPath::Parse("//Game/Main/Content/Maps/Forest.level");
	REQUIRE(path.has_value());
	CHECK(path->View() == "//Game/Main/Content/Maps/Forest.level");
	CHECK(path->Depot() == "Game");
	CHECK(path->Stream() == "Main");
	CHECK(path->StreamRoot() == "//Game/Main");
	CHECK(path->StreamPath() == "Content/Maps/Forest.level");
	CHECK(path->FileName() == "Forest.level");
	CHECK(path->Folded() == "//game/main/content/maps/forest.level");
	CHECK(path->FoldedStreamPath() == "content/maps/forest.level");
	CHECK(Format("{}", *path) == "//Game/Main/Content/Maps/Forest.level");

	Result<DepotPath> shallow = DepotPath::Parse("//D/S/F");
	REQUIRE(shallow.has_value());
	CHECK(shallow->Depot() == "D");
	CHECK(shallow->Stream() == "S");
	CHECK(shallow->StreamPath() == "F");
	CHECK(shallow->FileName() == "F");

	Result<DepotPath> joined = DepotPath::FromParts("//Game/Main", "Source/Main.cpp");
	REQUIRE(joined.has_value());
	CHECK(joined->View() == "//Game/Main/Source/Main.cpp");
}

TEST_CASE("A depot path accepts names the rules allow")
{
	const char* const accepted[] = {
		"//Game/Main/File",
		"//Game/Main/.gitignore",
		"//Game/Main/A b/c d.txt",
		"//Game/Main/ leading space.txt",
		"//Game/Main/a..b",
		"//Game/Main/...hidden",
		"//Game/Main/Cone/file.txt.bak",
		"//Game/Main/CONSOLE.txt",
		"//Game/Main/com10",
		"//Game/Main/Caf\xC3\xA9/\xE6\x97\xA5\xE6\x9C\xAC.txt",
		"//Game/Main/emoji\xF0\x9F\x8D\xAA.txt",
		"//Game/Main/a+b-c_d=e,f;g'h!i$j%k&l(m)n[o]p{q}r~s`t^u",
	};

	for (const char* text : accepted)
	{
		INFO(doctest::String(text));
		CHECK(DepotPath::Parse(text).has_value());
	}
}

TEST_CASE("A depot path refuses every form the rules name")
{
	String too_long_segment("//Game/Main/");
	too_long_segment.Resize(too_long_segment.Size() + kMaxPathSegmentSize + 1, 'a');
	String longest_segment("//Game/Main/");
	longest_segment.Resize(longest_segment.Size() + kMaxPathSegmentSize, 'a');
	String too_long_path("//Game/Main");

	while (too_long_path.Size() <= kMaxDepotPathSize)
	{
		too_long_path.Append("/abcdefgh");
	}

	CHECK(DepotPath::Parse(longest_segment.View()).has_value());
	CHECK_FALSE(DepotPath::Parse(too_long_segment.View()).has_value());
	CHECK_FALSE(DepotPath::Parse(too_long_path.View()).has_value());

	struct Case
	{
		StringView Text;
		StringView Reason;
	};

	const Case refused[] = {
		{"", "doesn't start with //"},
		{"Game/Main/File", "doesn't start with //"},
		{"/Game/Main/File", "doesn't start with //"},
		{"//Game/Main", "needs a depot, a stream and a file"},
		{"//Game", "needs a depot, a stream and a file"},
		{"//", "empty segment"},
		{"///Main/File", "empty segment"},
		{"//Game//File", "empty segment"},
		{"//Game/Main/Dir//File", "empty segment"},
		{"//Game/Main/Dir/", "empty segment"},
		{"//Game/Main/./File", "'.' segment"},
		{"//Game/Main/../File", "'..' segment"},
		{"//Game/../Main/File", "'..' segment"},
		{"//Game/Main/a<b", "'<'"},
		{"//Game/Main/a>b", "'>'"},
		{"//Game/Main/a:b", "':'"},
		{"//Game/Main/a\"b", "'\"'"},
		{"//Game/Main/a|b", "'|'"},
		{"//Game/Main/a?b", "'?'"},
		{"//Game/Main/a*b", "'*'"},
		{"//Game/Main/a@b", "'@'"},
		{"//Game/Main/a#b", "'#'"},
		{"//Game/Main/a\\b", "'\\'"},
		{"//Game/Main/a\tb", "U+0009"},
		{"//Game/Main/a\x1F"
		 "b",
		 "U+001F"},
		{"//Game/Main/a\x7F"
		 "b",
		 "U+007F"},
		{"//Game/Main/a\xC2\x85"
		 "b",
		 "U+0085"},
		{"//Game/Main/file.", "ends in a dot"},
		{"//Game/Main/file ", "ends in a space"},
		{"//Game/Main/Dir./file", "ends in a dot"},
		{"//Game/Main/CON", "device"},
		{"//Game/Main/con.txt", "device"},
		{"//Game/Main/Dir/Nul.tar.gz", "device"},
		{"//Game/Main/Con/file.txt", "device"},
		{"//Game/Main/COM1", "device"},
		{"//Game/Main/com0", "device"},
		{"//Game/Main/LPT0.txt", "device"},
		{"//Game/Main/COM\xC2\xB9", "device"},
		{"//Game/Main/lpt\xC2\xB3.log", "device"},
		{"//Game/Main/CONIN$", "device"},
		{"//Game/Main/conout$.txt", "device"},
		{"//Game/Main/lpt9.log", "device"},
		{"//Game/Main/AUX", "device"},
		{"//Game/Main/PRN.x", "device"},
		{"//Game/Main/bad\xC3", "UTF-8"},
		{"//Game/Main/bad\xC0\xAF", "UTF-8"},
		{"//Game/Main/bad\xED\xA0\x80", "UTF-8"},
		{"//Game/Main/bad\xFF", "UTF-8"},
	};

	for (const Case& entry : refused)
	{
		INFO(doctest::String(entry.Text.Data(), static_cast<unsigned>(entry.Text.Size())));
		Result<DepotPath> path = DepotPath::Parse(entry.Text);
		REQUIRE_FALSE(path.has_value());
		CHECK(path.error().Message().Contains(entry.Reason));
	}

	String with_nul("//Game/Main/a");
	with_nul.PushBack('\0');
	with_nul.Append("b");
	CHECK_FALSE(DepotPath::Parse(with_nul.View()).has_value());
}

TEST_CASE("Stream paths and single segments follow the same rules")
{
	CHECK(ValidateStreamPath("Content/Maps/Forest.level").has_value());
	CHECK(ValidateStreamPath("File").has_value());
	CHECK_FALSE(ValidateStreamPath("").has_value());
	CHECK_FALSE(ValidateStreamPath("/Content").has_value());
	CHECK_FALSE(ValidateStreamPath("Content/").has_value());
	CHECK_FALSE(ValidateStreamPath("Content/../x").has_value());

	CHECK(ValidatePathSegment("Main.cpp").has_value());
	CHECK_FALSE(ValidatePathSegment("a/b").has_value());
	Result<> bad = ValidatePathSegment("x?");
	REQUIRE_FALSE(bad.has_value());
	CHECK(bad.error().Message().Contains("The path segment 'x?' is refused"));
}

TEST_CASE("Case folding covers ASCII and the European alphabets and keeps everything else")
{
	struct Case
	{
		StringView Text;
		StringView Folded;
	};

	const Case cases[] = {
		{"ABCXYZ abcxyz 019_-.", "abcxyz abcxyz 019_-."},
		{"//Game/Main/Hash.HPP", "//game/main/hash.hpp"},
		{"\xC3\x89T\xC3\x89", "\xC3\xA9t\xC3\xA9"},
		{"\xC3\x97", "\xC3\x97"},
		{"\xC3\x9F", "\xC3\x9F"},
		{"\xC4\x80\xC4\x81", "\xC4\x81\xC4\x81"},
		{"\xC5\x81\xC3\x93"
		 "D\xC5\xB9",
		 "\xC5\x82\xC3\xB3"
		 "d\xC5\xBA"},
		{"\xC5\xB8", "\xC3\xBF"},
		{"\xC5\xBF", "s"},
		{"\xC2\xB5", "\xCE\xBC"},
		{"\xCE\x91\xCE\xA9\xCE\x86", "\xCE\xB1\xCF\x89\xCE\xAC"},
		{"\xCF\x82", "\xCF\x83"},
		{"\xCD\xB0\xCD\xBF", "\xCD\xB1\xCF\xB3"},
		{"\xCF\x8F\xCF\x90\xCF\x91\xCF\x95\xCF\x96", "\xCF\x97\xCE\xB2\xCE\xB8\xCF\x86\xCF\x80"},
		{"\xCF\x98\xCF\xAE", "\xCF\x99\xCF\xAF"},
		{"\xCF\xB0\xCF\xB1\xCF\xB4\xCF\xB5", "\xCE\xBA\xCF\x81\xCE\xB8\xCE\xB5"},
		{"\xCF\xB7\xCF\xB9\xCF\xBA\xCF\xBD\xCF\xBF", "\xCF\xB8\xCF\xB2\xCF\xBB\xCD\xBB\xCD\xBD"},
		{"\xCF\x97\xCF\xB6\xCF\xBC", "\xCF\x97\xCF\xB6\xCF\xBC"},
		{"\xD0\x96\xD0\x81\xD0\xAF", "\xD0\xB6\xD1\x91\xD1\x8F"},
		{"\xE6\x97\xA5\xE6\x9C\xAC", "\xE6\x97\xA5\xE6\x9C\xAC"},
		{"\xEF\xBC\xA1", "\xEF\xBC\xA1"},
	};

	for (const Case& entry : cases)
	{
		INFO(doctest::String(entry.Text.Data(), static_cast<unsigned>(entry.Text.Size())));
		CHECK(FoldPathCase(entry.Text) == entry.Folded);
		CHECK(FoldPathCase(FoldPathCase(entry.Text).View()) == entry.Folded);
	}
}

TEST_CASE("Paths that differ only in case name one file, and renaming between them is a case-only rename")
{
	Result<DepotPath> lower = DepotPath::Parse("//Game/Main/Source/hash.hpp");
	Result<DepotPath> upper = DepotPath::Parse("//Game/Main/Source/Hash.hpp");
	Result<DepotPath> depot_case = DepotPath::Parse("//GAME/main/SOURCE/HASH.HPP");
	Result<DepotPath> accented = DepotPath::Parse("//Game/Main/Source/\xC3\x89t\xC3\xA9.txt");
	Result<DepotPath> accented_lower = DepotPath::Parse("//Game/Main/Source/\xC3\xA9t\xC3\xA9.txt");
	Result<DepotPath> other = DepotPath::Parse("//Game/Main/Source/Hash.cpp");
	REQUIRE(lower.has_value());
	REQUIRE(upper.has_value());
	REQUIRE(depot_case.has_value());
	REQUIRE(accented.has_value());
	REQUIRE(accented_lower.has_value());
	REQUIRE(other.has_value());

	CHECK(lower->IsSameFile(*upper));
	CHECK(lower->IsCaseOnlyRename(*upper));
	CHECK_FALSE(*lower == *upper);
	CHECK(lower->IsSameFile(*depot_case));
	CHECK(accented->IsCaseOnlyRename(*accented_lower));
	CHECK_FALSE(lower->IsCaseOnlyRename(*lower));
	CHECK(lower->IsSameFile(*lower));
	CHECK_FALSE(lower->IsSameFile(*other));
	CHECK_FALSE(lower->IsCaseOnlyRename(*other));
}

TEST_CASE("Depot ids are distinct types and format as numbers, a pending change with its p")
{
	CHECK(Format("{}", ChangeId(1204)) == "1204");
	CHECK(Format("{}", PendingChangeId(31)) == "p31");
	CHECK(Format("{}", FileId(7)) == "7");
	CHECK(Format("{}", UserId(0)) == "0");
	static_assert(!std::is_convertible_v<ChangeId, PendingChangeId>);
	static_assert(!std::is_convertible_v<uint64, FileId>);
	static_assert(sizeof(WorkspaceId) == 8 && sizeof(StreamId) == 8 && sizeof(DepotId) == 8);
}
