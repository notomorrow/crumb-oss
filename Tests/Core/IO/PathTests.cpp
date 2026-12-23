// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/Path.hpp>

using namespace CR;

TEST_CASE("JoinPath adds one slash and skips an empty folder")
{
	CHECK(JoinPath(StringView("Content"), StringView("Props/Crate")) == StringView("Content/Props/Crate"));
	CHECK(JoinPath(StringView("Content/"), StringView("Props")) == StringView("Content/Props"));
	CHECK(JoinPath(StringView(), StringView("Props")) == StringView("Props"));
	CHECK(JoinPath(StringView("Content"), StringView()) == StringView("Content/"));
}

TEST_CASE("NormalizeSlashes turns every backslash into a slash")
{
	CHECK(NormalizeSlashes(StringView("A\\B\\C")) == StringView("A/B/C"));
	CHECK(NormalizeSlashes(StringView("A/B")) == StringView("A/B"));
}

TEST_CASE("FolderOf and FileNameOf split at the last slash")
{
	CHECK(FolderOf(StringView("Props/Crate.cdf")) == StringView("Props/"));
	CHECK(FileNameOf(StringView("Props/Crate.cdf")) == StringView("Crate.cdf"));
	CHECK(FolderOf(StringView("Crate")).IsEmpty());
	CHECK(FileNameOf(StringView("Crate")) == StringView("Crate"));
	CHECK(FileNameOf(StringView("A/B/")).IsEmpty());
}

TEST_CASE("StemOf returns the file name without its folder or extension")
{
	CHECK(StemOf(StringView("Themes/Dark.cdf")) == StringView("Dark"));
	CHECK(StemOf(StringView("Dark.cdf")) == StringView("Dark"));
	CHECK(StemOf(StringView("Dir.d/Dark")) == StringView("Dark"));
	CHECK(StemOf(StringView("A/Archive.tar.gz")) == StringView("Archive.tar"));
	CHECK(StemOf(StringView("A/.hidden")) == StringView(".hidden"));
	CHECK(StemOf(StringView("A/name.")) == StringView("name"));
	CHECK(StemOf(StringView("A/..")) == StringView(".."));
	CHECK(StemOf(StringView("A/B/")).IsEmpty());
}

TEST_CASE("NormalizeRelativePath accepts a clean relative path and refuses the rest")
{
	const Result<String> good = NormalizeRelativePath(StringView("Props\\Crate"));

	REQUIRE(good.has_value());
	CHECK(*good == StringView("Props/Crate"));

	CHECK_FALSE(NormalizeRelativePath(StringView()).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("/Abs")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("\\Abs")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("C:/Drive")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("../Up")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("A/../B")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("A/./B")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("A//B")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("A/")).has_value());
}

TEST_CASE("NormalizeRelativePath refuses names a file system would change or hide")
{
	CHECK_FALSE(NormalizeRelativePath(StringView("\xC3")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props./Crate")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/Crate.")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/Crate ")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/Crate:stream")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/a<b")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/a|b")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/a?b")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/a*b")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView(
										  "Props/a\x01"
										  "b"))
	                .has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/CON")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/nul.txt")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/COM3")).has_value());
	CHECK_FALSE(NormalizeRelativePath(StringView("Props/lpt9")).has_value());

	CHECK(NormalizeRelativePath(StringView("Props/COM0")).has_value());
	CHECK(NormalizeRelativePath(StringView("Props/Console")).has_value());
	CHECK(NormalizeRelativePath(StringView("Props/\xC3\xA9t\xC3\xA9")).has_value());
}

TEST_CASE("MakePathKey folds ASCII letters only and leaves every other byte alone")
{
	CHECK(MakePathKey(StringView("Props/CRATE_01")) == StringView("props/crate_01"));
	CHECK(MakePathKey(StringView("already/low")) == StringView("already/low"));
	CHECK(MakePathKey(StringView("\xC3\x96lfass")) == StringView("\xC3\x96lfass"));
	CHECK(MakePathKey(StringView("\xC2\xB5")) != MakePathKey(StringView("\xCE\xBC")));
	CHECK(MakePathKey(StringView("\xC3\x9F")) != MakePathKey(StringView("\xE1\xBA\x9E")));
	CHECK(MakePathKey(StringView("\xC3\x84")) != MakePathKey(StringView("\xC3\xA4")));
	CHECK(MakePathKey(StringView("A\xC3")) == StringView("a\xC3"));
}

TEST_CASE("MakeSafeFileName cleans a name and keeps it off the names Windows reserves")
{
	CHECK(MakeSafeFileName(StringView("My Game: Part 2"), StringView("Game")) == StringView("My Game_ Part 2"));
	CHECK(MakeSafeFileName(StringView("??"), StringView("Game")) == StringView("Game"));
	CHECK(MakeSafeFileName(StringView("con"), StringView("Game")) == StringView("con_"));
	CHECK(MakeSafeFileName(StringView("LPT1"), StringView("Game")) == StringView("LPT1_"));
	CHECK(MakeSafeFileName(StringView("Console"), StringView("Game")) == StringView("Console"));
}

TEST_CASE("CollapseDotSegments removes dots, cancels dot-dots, and keeps a dot-dot with nothing to cancel")
{
	CHECK(CollapseDotSegments(StringView("A/./B")) == StringView("A/B"));
	CHECK(CollapseDotSegments(StringView("A/B/../C")) == StringView("A/C"));
	CHECK(CollapseDotSegments(StringView("A/Deep/../../B")) == StringView("B"));
	CHECK(CollapseDotSegments(StringView("../A")) == StringView("../A"));
	CHECK(CollapseDotSegments(StringView("A/../../B")) == StringView("../B"));
	CHECK(CollapseDotSegments(StringView("A\\B\\..\\C")) == StringView("A/C"));
	CHECK(CollapseDotSegments(StringView("/A/../B")) == StringView("/B"));
	CHECK(CollapseDotSegments(StringView("A//B")) == StringView("A/B"));
	CHECK(CollapseDotSegments(StringView("")).IsEmpty());
}

TEST_CASE("CollapseDotSegments keeps a drive, UNC or slash root and never climbs above it")
{
	CHECK(CollapseDotSegments(StringView("C:/../X")) == StringView("C:/X"));
	CHECK(CollapseDotSegments(StringView("C:/A/../../X")) == StringView("C:/X"));
	CHECK(CollapseDotSegments(StringView("C:\\A\\..\\B")) == StringView("C:/B"));
	CHECK(CollapseDotSegments(StringView("C:A/../../X")) == StringView("C:../X"));
	CHECK(CollapseDotSegments(StringView("//server/share/a")) == StringView("//server/share/a"));
	CHECK(CollapseDotSegments(StringView("//server/share/a/../../b")) == StringView("//server/share/b"));
	CHECK(CollapseDotSegments(StringView("/../a")) == StringView("/a"));
	CHECK(CollapseDotSegments(StringView("/")) == StringView("/"));
}

TEST_CASE("CollapseDotSegments keeps the two slashes of a server or device path")
{
	CHECK(CollapseDotSegments(StringView("//server")) == StringView("//server"));
	CHECK(CollapseDotSegments(StringView("//server/./a")) == StringView("//server/a"));
	CHECK(CollapseDotSegments(StringView("//server/../a")) == StringView("//server/a"));
	CHECK(CollapseDotSegments(StringView("//server/share/./a")) == StringView("//server/share/a"));
	CHECK(CollapseDotSegments(StringView("//./C:/x/../y")) == StringView("//./C:/y"));
	CHECK(CollapseDotSegments(StringView("//?/C:/x/../../y")) == StringView("//?/C:/y"));
	CHECK(CollapseDotSegments(StringView("\\\\server\\share\\..\\a")) == StringView("//server/share/a"));
}

TEST_CASE("IsAbsolutePath sees a slash, a backslash or a drive letter")
{
	CHECK(IsAbsolutePath(StringView("/A")));
	CHECK(IsAbsolutePath(StringView("\\\\server\\share")));
	CHECK(IsAbsolutePath(StringView("//server/share")));
	CHECK(IsAbsolutePath(StringView("C:/A")));
	CHECK(IsAbsolutePath(StringView("C:\\foo")));
	CHECK(IsAbsolutePath(StringView("d:/A")));
	CHECK_FALSE(IsAbsolutePath(StringView("A/B")));
	CHECK_FALSE(IsAbsolutePath(StringView("")));
	CHECK_FALSE(IsAbsolutePath(StringView("1:/A")));
	CHECK_FALSE(IsAbsolutePath(StringView("C:foo")));
}

TEST_CASE("IsAbsolutePath gives the same answer whichever slashes a path uses")
{
	CHECK(IsAbsolutePath(StringView("\\foo")));
	CHECK(IsAbsolutePath(StringView("/foo")) == IsAbsolutePath(StringView("\\foo")));
	CHECK(IsAbsolutePath(StringView("C:/foo")) == IsAbsolutePath(StringView("C:\\foo")));
	CHECK(IsAbsolutePath(StringView("//server/share")) == IsAbsolutePath(StringView("\\\\server\\share")));
}

TEST_CASE("ResolveRelativeToFile joins a relative path to the folder of the file and keeps an absolute one")
{
	CHECK(
		ResolveRelativeToFile(StringView("Dir/Main.cdf"), StringView("../Shared/A.cdf")) == StringView("Shared/A.cdf"));
	CHECK(ResolveRelativeToFile(StringView("Dir\\Main.cdf"), StringView("Sub\\A.cdf")) == StringView("Dir/Sub/A.cdf"));
	CHECK(
		ResolveRelativeToFile(StringView("Main.cdf"), StringView("C:/Shared/A.cdf")) == StringView("C:/Shared/A.cdf"));
	CHECK(
		ResolveRelativeToFile(StringView("Dir/Main.cdf"), StringView("/Shared/A.cdf")) == StringView("/Shared/A.cdf"));
	CHECK(
		ResolveRelativeToFile(StringView("Dir/Main.cdf"), StringView("\\Shared\\A.cdf")) ==
		StringView("/Shared/A.cdf"));
}

TEST_CASE("IsUsablePath refuses bad UTF-8 and a null character")
{
	CHECK(IsUsablePath(StringView("Dir/A.cdf")));
	CHECK_FALSE(IsUsablePath(StringView("a\xC3")));
	CHECK_FALSE(IsUsablePath(StringView("a\0b", 3)));
}

TEST_CASE("ReplacePathExtension replaces only the file name's extension, and adds one where there is none")
{
	CHECK(ReplacePathExtension("Out/atlas.jpg", ".png") == "Out/atlas.png");
	CHECK(ReplacePathExtension("Out/atlas.PNG", ".png") == "Out/atlas.png");
	CHECK(ReplacePathExtension("Out.v2/atlas", ".cdf") == "Out.v2/atlas.cdf");
	CHECK(ReplacePathExtension("Out/atlas.tar.gz", ".cdf") == "Out/atlas.tar.cdf");
	CHECK(ReplacePathExtension(".hidden", ".png") == ".hidden.png");
	CHECK(ReplacePathExtension("Out/.hidden", ".png") == "Out/.hidden.png");
	CHECK(ReplacePathExtension("Out/", ".png") == "Out/.png");
}

TEST_CASE("IsPathInsideFolder collapses dot parts and needs a separator after the folder")
{
	CHECK(IsPathInsideFolder(StringView("C:/a/model/props/../textures/wood.png"), StringView("C:/a/model/")));
	CHECK(IsPathInsideFolder(StringView("C:/A/Model/wood.png"), StringView("c:/a/model")));
	CHECK(IsPathInsideFolder(StringView("C:\\a\\model\\wood.png"), StringView("C:/a/model/")));
	CHECK_FALSE(IsPathInsideFolder(StringView("C:/a/model2/wood.png"), StringView("C:/a/model/")));
	CHECK_FALSE(IsPathInsideFolder(StringView("C:/a/model2/wood.png"), StringView("C:/a/model")));
	CHECK_FALSE(IsPathInsideFolder(StringView("C:/a/model/../wood.png"), StringView("C:/a/model/")));
	CHECK_FALSE(IsPathInsideFolder(StringView("C:/a/model/"), StringView("C:/a/model/")));
	CHECK(IsPathInsideFolder(StringView("props/../wood.png"), StringView()));
	CHECK_FALSE(IsPathInsideFolder(StringView("props/../../wood.png"), StringView()));
	CHECK_FALSE(IsPathInsideFolder(StringView(".."), StringView()));
	CHECK_FALSE(IsPathInsideFolder(StringView("/wood.png"), StringView()));
}
