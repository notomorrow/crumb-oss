// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Depot/RevisionSpec.hpp>

using namespace CR;

TEST_CASE("Revision specifiers parse every form Depot.md lists")
{
	Result<RevisionSpec> at = RevisionSpec::Parse("File@1204");
	REQUIRE(at.has_value());
	CHECK(at->Path == "File");
	REQUIRE(at->Revision.Is<RevisionAtChange>());
	CHECK(at->Revision.Get<RevisionAtChange>().Change == ChangeId(1204));

	Result<RevisionSpec> number = RevisionSpec::Parse("Source/Main.cpp#3");
	REQUIRE(number.has_value());
	CHECK(number->Path == "Source/Main.cpp");
	REQUIRE(number->Revision.Is<RevisionNumber>());
	CHECK(number->Revision.Get<RevisionNumber>().Number == 3);

	Result<RevisionSpec> local = RevisionSpec::Parse("C:\\C#Projects\\me@work\\Main.cpp#3");
	REQUIRE(local.has_value());
	CHECK(local->Path == "C:\\C#Projects\\me@work\\Main.cpp");
	CHECK(local->Revision.Get<RevisionNumber>().Number == 3);

	Result<RevisionSpec> no_revision = RevisionSpec::Parse("/Users/me@work/C#/Main.cpp");
	REQUIRE(no_revision.has_value());
	CHECK(no_revision->Path == "/Users/me@work/C#/Main.cpp");
	CHECK_FALSE(no_revision->HasRevision());

	Result<RevisionSpec> under = RevisionSpec::Parse("/Users/me@work/C#/Main.cpp@p31");
	REQUIRE(under.has_value());
	CHECK(under->Path == "/Users/me@work/C#/Main.cpp");
	CHECK(under->Revision.Is<RevisionShelf>());

	Result<RevisionSpec> head = RevisionSpec::Parse("File#head");
	REQUIRE(head.has_value());
	CHECK(head->Revision.Is<RevisionHead>());

	Result<RevisionSpec> have = RevisionSpec::Parse("//Game/Main/File#have");
	REQUIRE(have.has_value());
	CHECK(have->Path == "//Game/Main/File");
	CHECK(have->Revision.Is<RevisionHave>());

	Result<RevisionSpec> shelf = RevisionSpec::Parse("File@p31");
	REQUIRE(shelf.has_value());
	REQUIRE(shelf->Revision.Is<RevisionShelf>());
	CHECK(shelf->Revision.Get<RevisionShelf>().Change == PendingChangeId(31));

	Result<RevisionSpec> alone = RevisionSpec::Parse("@1204");
	REQUIRE(alone.has_value());
	CHECK(alone->Path.IsEmpty());
	REQUIRE(alone->Revision.Is<RevisionAtChange>());
	CHECK(alone->Revision.Get<RevisionAtChange>().Change == ChangeId(1204));

	Result<RevisionSpec> plain = RevisionSpec::Parse("Content/Maps/...");
	REQUIRE(plain.has_value());
	CHECK(plain->Path == "Content/Maps/...");
	CHECK_FALSE(plain->HasRevision());

	Result<RevisionSpec> keywords = RevisionSpec::Parse("File#HEAD");
	REQUIRE(keywords.has_value());
	CHECK(keywords->Revision.Is<RevisionHead>());

	Result<RevisionSpec> zero = RevisionSpec::Parse("@0");
	REQUIRE(zero.has_value());
	CHECK(zero->Revision.Get<RevisionAtChange>().Change == ChangeId(0));

	Result<RevisionSpec> biggest = RevisionSpec::Parse("@18446744073709551615");
	REQUIRE(biggest.has_value());
	CHECK(biggest->Revision.Get<RevisionAtChange>().Change == ChangeId(~uint64(0)));
}

TEST_CASE("Revision specifiers write back to the text they were read from")
{
	const char* const texts[] = {
		"File@1204",
		"File#3",
		"File#head",
		"File#have",
		"File@p31",
		"@1204",
		"@p7",
		"Content/Maps/...",
		"Dir/Sub/File.txt#4294967295",
	};

	for (const char* text : texts)
	{
		INFO(doctest::String(text));
		Result<RevisionSpec> spec = RevisionSpec::Parse(text);
		REQUIRE(spec.has_value());
		CHECK(spec->ToString() == text);
		Result<RevisionSpec> again = RevisionSpec::Parse(spec->ToString().View());
		REQUIRE(again.has_value());
		CHECK(again->Path == spec->Path);
		CHECK(again->HasRevision() == spec->HasRevision());
		CHECK((!spec->HasRevision() || again->Revision == spec->Revision));
	}
}

TEST_CASE("Malformed revision specifiers are refused with a message")
{
	const char* const refused[] = {
		"",
		"File@",
		"File#",
		"@",
		"#",
		"#3",
		"#head",
		"File@abc",
		"File@12a",
		"File@-1",
		"File@+1",
		"File@ 12",
		"File@0x10",
		"File@18446744073709551616",
		"File#0",
		"File#-1",
		"File#4294967296",
		"File#tip",
		"File#heads",
		"File@p",
		"File@p0",
		"File@px",
		"File@p-3",
		"File@12#3",
		"File#3@12",
		"File@12@13",
		"File##3",
		"Folder#1/File@12#3",
	};

	for (const char* text : refused)
	{
		INFO(doctest::String(text));
		Result<RevisionSpec> spec = RevisionSpec::Parse(text);
		REQUIRE_FALSE(spec.has_value());
		CHECK_FALSE(spec.error().Message().IsEmpty());
	}
}
