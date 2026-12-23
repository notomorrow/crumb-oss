// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Shared/TempPath.hpp>

#include <filesystem>
#include <string>
#include <system_error>

using namespace CR;

namespace {

String ReadText(StringView path)
{
	const Result<ByteBuffer> bytes = ReadFileBytes(path);
	REQUIRE(bytes.has_value());

	return String(StringView(reinterpret_cast<const char*>(bytes->Data()), bytes->Size()));
}


const ListedFile* FindListed(const Array<ListedFile>& files, StringView relative_path)
{
	for (const ListedFile& file : files)
	{
		if (file.Path.View() == relative_path)
		{
			return &file;
		}
	}

	return nullptr;
}

#if !defined(_WIN32)

std::filesystem::perms GetPermissions(const String& path)
{
	return std::filesystem::status(std::filesystem::path(path.CStr())).permissions();
}

void SetPermissions(const String& path, std::filesystem::perms permissions)
{
	std::filesystem::permissions(
		std::filesystem::path(path.CStr()),
		permissions,
		std::filesystem::perm_options::replace);
}

#endif

} // namespace

TEST_CASE("ListFiles lists every file below the root with its relative path, size and write time")
{
	TempPath folder("ListFiles", true);
	REQUIRE(CreateFolders(folder.Sub("Source/Deep").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("a.txt").View(), StringView("hello")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("Source/b.cpp").View(), StringView("")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("Source/Deep/c.bin").View(), StringView("123456789")).has_value());

	Array<ListedFile> found;
	REQUIRE(ListFiles(folder.View(), Span<const StringView>(), found).has_value());
	REQUIRE(found.Size() == 3);

	const ListedFile* a = FindListed(found, StringView("a.txt"));
	const ListedFile* b = FindListed(found, StringView("Source/b.cpp"));
	const ListedFile* c = FindListed(found, StringView("Source/Deep/c.bin"));
	REQUIRE(a != nullptr);
	REQUIRE(b != nullptr);
	REQUIRE(c != nullptr);
	CHECK(a->Size == 5);
	CHECK(b->Size == 0);
	CHECK(c->Size == 9);
	CHECK(a->WriteTime == *GetWriteTime(folder.Sub("a.txt").View()));
	CHECK(c->WriteTime == *GetWriteTime(folder.Sub("Source/Deep/c.bin").View()));
}

TEST_CASE("ListFiles never enters a skipped folder name at any depth, and fails for a missing root")
{
	TempPath folder("ListFilesSkip", true);
	REQUIRE(CreateFolders(folder.Sub(".crumb/Cache").View()).has_value());
	REQUIRE(CreateFolders(folder.Sub("Sub/.crumb").View()).has_value());
	REQUIRE(CreateFolders(folder.Sub("Sub/.crumbish").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub(".crumb/State.db").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub(".crumb/Cache/chunk").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("Sub/.crumb/inner").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("Sub/.crumbish/kept").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub(".crumbignore").View(), StringView("x")).has_value());

	const StringView skipped[] = {StringView(".crumb")};
	Array<ListedFile> found;
	REQUIRE(ListFiles(folder.View(), Span<const StringView>(skipped), found).has_value());

	CHECK(found.Size() == 2);
	CHECK(FindListed(found, StringView(".crumbignore")) != nullptr);
	CHECK(FindListed(found, StringView("Sub/.crumbish/kept")) != nullptr);

	Array<ListedFile> none;
	CHECK_FALSE(ListFiles(folder.Sub("missing").View(), Span<const StringView>(), none).has_value());
	CHECK(none.IsEmpty());
}

#if !defined(_WIN32)

TEST_CASE("ListFiles doesn't loop through a link to a parent folder")
{
	TempPath folder("ListFilesLink", true);
	REQUIRE(CreateFolders(folder.Sub("real").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("real/a.txt").View(), StringView("x")).has_value());

	std::error_code error;
	std::filesystem::create_directory_symlink(
		std::filesystem::path(folder.Path().CStr()),
		std::filesystem::path(folder.Sub("real/up").CStr()),
		error);
	REQUIRE_FALSE(error);

	Array<ListedFile> found;
	CHECK(ListFiles(folder.View(), Span<const StringView>(), found).has_value());
	CHECK(found.Size() == 1);
}

TEST_CASE("A folder that can't be read fails ListFiles, with the files elsewhere still listed")
{
	TempPath folder("ListFilesDenied", true);
	REQUIRE(CreateFolders(folder.Sub("open").View()).has_value());
	REQUIRE(CreateFolders(folder.Sub("locked").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("open/a.txt").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("locked/b.txt").View(), StringView("x")).has_value());
	SetPermissions(folder.Sub("locked"), std::filesystem::perms::none);

	Array<ListedFile> found;
	const Result<> listed = ListFiles(folder.View(), Span<const StringView>(), found);
	SetPermissions(folder.Sub("locked"), std::filesystem::perms::owner_all);

	if (std::filesystem::exists(std::filesystem::path(folder.Sub("locked/b.txt").CStr())) && found.Size() == 2)
	{
		MESSAGE("Running with permission to read any folder, so the denied folder was listed");

		return;
	}

	CHECK_FALSE(listed.has_value());
	REQUIRE(found.Size() == 1);
	CHECK(found[0].Path == StringView("open/a.txt"));
}

#endif

TEST_CASE("GetFileSize reads a file's size and fails for a missing file")
{
	TempPath folder("FileSize", true);
	REQUIRE(WriteTextFileAtomically(folder.Sub("empty").View(), StringView("")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("five").View(), StringView("12345")).has_value());

	CHECK(*GetFileSize(folder.Sub("empty").View()) == 0);
	CHECK(*GetFileSize(folder.Sub("five").View()) == 5);
	CHECK_FALSE(GetFileSize(folder.Sub("missing").View()).has_value());
}

TEST_CASE("A read-only file reads back as read-only and can be made writable again")
{
	TempPath folder("ReadOnly", true);
	const String file = folder.Sub("a.txt");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("old")).has_value());

	CHECK_FALSE(*IsFileReadOnly(file.View()));

	REQUIRE(SetFileReadOnly(file.View(), true).has_value());
	CHECK(*IsFileReadOnly(file.View()));
	CHECK(SetFileReadOnly(file.View(), true).has_value());
	CHECK(*IsFileReadOnly(file.View()));

	File writer;
	CHECK_FALSE(writer.Open(file.View(), File::EModType::Write, File::EDataType::Binary).has_value());
	CHECK(ReadText(file.View()) == StringView("old"));

	REQUIRE(SetFileReadOnly(file.View(), false).has_value());
	CHECK_FALSE(*IsFileReadOnly(file.View()));
	REQUIRE(WriteFileFlushed(file.View(), Span<const char>("new", 3).ToByteView()).has_value());
	CHECK(ReadText(file.View()) == StringView("new"));

	CHECK_FALSE(SetFileReadOnly(folder.Sub("missing").View(), true).has_value());
	CHECK_FALSE(IsFileReadOnly(folder.Sub("missing").View()).has_value());
}

#if !defined(_WIN32)

TEST_CASE("SetFileReadOnly clears only the write bits and gives the owner's write bit back")
{
	TempPath folder("ReadOnlyBits", true);
	const String file = folder.Sub("a.sh");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("x")).has_value());
	SetPermissions(file, std::filesystem::perms(0764));

	REQUIRE(SetFileReadOnly(file.View(), true).has_value());
	CHECK(GetPermissions(file) == std::filesystem::perms(0544));

	REQUIRE(SetFileReadOnly(file.View(), false).has_value());
	CHECK(GetPermissions(file) == std::filesystem::perms(0744));
}

#endif

TEST_CASE("RenameFile moves a read-only sibling temp over a read-only file")
{
	TempPath folder("ReadOnlyRename", true);
	const String file = folder.Sub("a.txt");
	const String temporary = folder.Sub("a.txt.tmp");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("old")).has_value());
	REQUIRE(WriteTextFileAtomically(temporary.View(), StringView("new")).has_value());
	REQUIRE(SetFileReadOnly(file.View(), true).has_value());
	REQUIRE(SetFileReadOnly(temporary.View(), true).has_value());

	REQUIRE(RenameFile(temporary.View(), file.View()).has_value());

	CHECK_FALSE(FileExists(temporary.View()));
	CHECK(ReadText(file.View()) == StringView("new"));
	CHECK(*IsFileReadOnly(file.View()));

	REQUIRE(SetFileReadOnly(file.View(), false).has_value());
	CHECK(WriteTextFileAtomically(file.View(), StringView("edited")).has_value());
	CHECK(ReadText(file.View()) == StringView("edited"));
}

TEST_CASE("SetFileExecutable adds an execute bit where a read bit is and clears them all")
{
	TempPath folder("Executable", true);
	const String file = folder.Sub("run.sh");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("x")).has_value());

#if defined(_WIN32)
	CHECK(SetFileExecutable(file.View(), true).has_value());
	CHECK(SetFileExecutable(file.View(), false).has_value());
#else
	SetPermissions(file, std::filesystem::perms(0640));

	REQUIRE(SetFileExecutable(file.View(), true).has_value());
	CHECK(GetPermissions(file) == std::filesystem::perms(0750));

	REQUIRE(SetFileExecutable(file.View(), false).has_value());
	CHECK(GetPermissions(file) == std::filesystem::perms(0640));
#endif

	CHECK_FALSE(SetFileExecutable(folder.Sub("missing").View(), true).has_value());
}

TEST_CASE("RemoveFolder removes a tree with read-only files and leaves a link's target alone")
{
	TempPath folder("RemoveFolder", true);
	const String tree = folder.Sub("tree");
	const String outside = folder.Sub("outside");
	REQUIRE(CreateFolders(Format("{}/a/b", tree).View()).has_value());
	REQUIRE(CreateFolders(outside.View()).has_value());
	REQUIRE(WriteTextFileAtomically(Format("{}/a/b/locked.txt", tree).View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(Format("{}/top.txt", tree).View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(Format("{}/kept.txt", outside).View(), StringView("x")).has_value());
	REQUIRE(SetFileReadOnly(Format("{}/a/b/locked.txt", tree).View(), true).has_value());
	REQUIRE(SetFileReadOnly(Format("{}/top.txt", tree).View(), true).has_value());

	std::error_code error;
	std::filesystem::create_directory_symlink(
		std::filesystem::path(outside.CStr()),
		std::filesystem::path(Format("{}/a/link", tree).CStr()),
		error);
	const bool linked = !error;

	REQUIRE(RemoveFolder(tree.View()).has_value());

	CHECK_FALSE(FolderExists(tree.View()));
	CHECK(FileExists(Format("{}/kept.txt", outside).View()));

	if (!linked)
	{
		MESSAGE("No folder link could be made here, so only the read-only files were checked");
	}

	CHECK(RemoveFolder(tree.View()).has_value());
}
