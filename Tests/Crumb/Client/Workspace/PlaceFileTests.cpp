// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

using namespace CR;

TEST_CASE("PlaceFile: replaces a read-only file, writes CRLF, sets bits and keeps the write time")
{
	const TempPath folder("PlaceFileCrlf", true);
	const String root = folder.Sub("Ws");
	Result<Workspace> workspace = Workspace::Create(root.View(), MakeTestConfig(ELineEndings::CRLF));
	REQUIRE(workspace.has_value());

	const String local = Format("{}/Source/Deep/Main.cpp", root);
	REQUIRE(WriteTestFile(local.View(), "old contents"));
	REQUIRE(SetFileReadOnly(local.View(), true).has_value());

	Result<int64> reference_time = GetWriteTime(local.View());
	REQUIRE(reference_time.has_value());
	const int64 write_time = *reference_time - 3'600'000'000'000;

	const String temp = workspace->MakeTempPath();
	REQUIRE(WriteTestFile(temp.View(), "one\ntwo\r\nlone\rCR\n\nlast"));

	FileType text = FileType::Default(EFileTypeBase::Text);
	Result<PlacedFile> placed = PlaceFile(*workspace, temp.View(), "Source/Deep/Main.cpp", text, write_time);
	REQUIRE(placed.has_value());

	const String expected = "one\r\ntwo\r\r\nlone\rCR\r\n\r\nlast";
	CHECK(ReadTestFile(local.View()) == expected);
	CHECK(placed->Size == expected.Size());
	CHECK(placed->WriteTime == write_time);
	CHECK(*GetWriteTime(local.View()) == write_time);
	CHECK(*IsFileReadOnly(local.View()));
	CHECK_FALSE(IsExecutableFile(local.View()));
	CHECK_FALSE(FileExists(temp.View()));

	Array<ListedFile> leftovers;
	REQUIRE(ListFiles(workspace->GetTempFolder().View(), {}, leftovers).has_value());
	CHECK(leftovers.IsEmpty());

	const String tool_temp = workspace->MakeTempPath();
	REQUIRE(WriteTestFile(tool_temp.View(), "#!/bin/sh\necho hi\n"));
	FileType executable = FileType::Default(EFileTypeBase::Binary);
	executable.Flags = executable.Flags | EFileTypeFlags::Executable;
	Result<PlacedFile> tool = PlaceFile(*workspace, tool_temp.View(), "Tools/Run.sh", executable);
	REQUIRE(tool.has_value());
	const String tool_path = Format("{}/Tools/Run.sh", root);
	CHECK(ReadTestFile(tool_path.View()) == "#!/bin/sh\necho hi\n");
	CHECK(tool->Size == 18);
	CHECK(*IsFileReadOnly(tool_path.View()));
#if !CR_PLATFORM_WINDOWS
	CHECK(IsExecutableFile(tool_path.View()));
#endif

	const String writable_temp = workspace->MakeTempPath();
	REQUIRE(WriteTestFile(writable_temp.View(), "a\nb\n"));
	FileType writable = FileType::Default(EFileTypeBase::Binary);
	writable.Flags = writable.Flags | EFileTypeFlags::Writable;
	REQUIRE(PlaceFile(*workspace, writable_temp.View(), "Data/Baked.bin", writable).has_value());
	const String writable_path = Format("{}/Data/Baked.bin", root);
	CHECK(ReadTestFile(writable_path.View()) == "a\nb\n");
	CHECK_FALSE(*IsFileReadOnly(writable_path.View()));

	REQUIRE(MakeWritable(*workspace, "Source/Deep/Main.cpp").has_value());
	CHECK_FALSE(*IsFileReadOnly(local.View()));
	REQUIRE(MakeReadOnly(*workspace, "Source/Deep/Main.cpp", text).has_value());
	CHECK(*IsFileReadOnly(local.View()));

	const String bad_temp = workspace->MakeTempPath();
	REQUIRE(WriteTestFile(bad_temp.View(), "x"));
	CHECK_FALSE(PlaceFile(*workspace, bad_temp.View(), "../Escape.txt", text).has_value());
	CHECK_FALSE(FileExists(bad_temp.View()));
	CHECK_FALSE(FileExists(Format("{}/Escape.txt", folder.Path()).View()));
}

TEST_CASE("PlaceFile: an LF workspace places Text as it is stored")
{
	const TempPath folder("PlaceFileLf", true);
	const String root = folder.Sub("Ws");
	Result<Workspace> workspace = Workspace::Create(root.View(), MakeTestConfig(ELineEndings::LF));
	REQUIRE(workspace.has_value());

	const String temp = workspace->MakeTempPath();
	REQUIRE(WriteTestFile(temp.View(), "one\ntwo\n"));
	Result<PlacedFile> placed = PlaceFile(*workspace, temp.View(), "A.txt", FileType::Default(EFileTypeBase::Text));
	REQUIRE(placed.has_value());
	CHECK(ReadTestFile(Format("{}/A.txt", root).View()) == "one\ntwo\n");
	CHECK(placed->Size == 8);
	CHECK(placed->WriteTime == *GetWriteTime(Format("{}/A.txt", root).View()));
}

TEST_CASE("RemoveWorkspaceFile: deletes a read-only file and the folders it leaves empty")
{
	const TempPath folder("PlaceFileRemove", true);
	const String root = folder.Sub("Ws");
	Result<Workspace> workspace = Workspace::Create(root.View(), MakeTestConfig());
	REQUIRE(workspace.has_value());

	const String deep = Format("{}/A/B/C/File.txt", root);
	const String sibling = Format("{}/A/Keep.txt", root);
	REQUIRE(WriteTestFile(deep.View(), "x"));
	REQUIRE(WriteTestFile(sibling.View(), "y"));
	REQUIRE(SetFileReadOnly(deep.View(), true).has_value());

	Result<bool> removed = RemoveWorkspaceFile(*workspace, "A/B/C/File.txt");
	REQUIRE(removed.has_value());
	CHECK(*removed);
	CHECK_FALSE(FileExists(deep.View()));
	CHECK_FALSE(FolderExists(Format("{}/A/B", root).View()));
	CHECK(FolderExists(Format("{}/A", root).View()));
	CHECK(FileExists(sibling.View()));

	Result<bool> again = RemoveWorkspaceFile(*workspace, "A/B/C/File.txt");
	REQUIRE(again.has_value());
	CHECK_FALSE(*again);

	REQUIRE(RemoveWorkspaceFile(*workspace, "A/Keep.txt").has_value());
	CHECK_FALSE(FolderExists(Format("{}/A", root).View()));
	CHECK(FolderExists(root.View()));
	CHECK(FolderExists(workspace->GetStateFolder().View()));
}

TEST_CASE("MoveWorkspaceFile: renames into new folders, makes the target writable, removes emptied folders and renames case")
{
	const TempPath folder("MoveWorkspaceFile", true);
	const String root = folder.Sub("Ws");
	Result<Workspace> workspace = Workspace::Create(root.View(), MakeTestConfig());
	REQUIRE(workspace.has_value());

	const String source = Format("{}/Old/Deep/A.txt", root);
	REQUIRE(WriteTestFile(source.View(), "a\n"));
	REQUIRE(SetFileReadOnly(source.View(), true).has_value());

	Result<bool> moved = MoveWorkspaceFile(*workspace, "Old/Deep/A.txt", "New/Place/B.txt");
	REQUIRE(moved.has_value());
	CHECK(*moved);
	const String target = Format("{}/New/Place/B.txt", root);
	CHECK(ReadTestFile(target.View()) == "a\n");
	CHECK_FALSE(*IsFileReadOnly(target.View()));
	CHECK_FALSE(FileExists(source.View()));
	CHECK_FALSE(FolderExists(Format("{}/Old", root).View()));

	Result<bool> renamed = MoveWorkspaceFile(*workspace, "New/Place/B.txt", "New/Place/b.TXT");
	REQUIRE(renamed.has_value());
	CHECK(*renamed);
	Array<ListedFile> listed;
	REQUIRE(ListFiles(Format("{}/New/Place", root).View(), {}, listed).has_value());
	REQUIRE(listed.Size() == 1);
	CHECK(listed[0].Path == "b.TXT");

	Result<bool> absent = MoveWorkspaceFile(*workspace, "Gone.txt", "Elsewhere.txt");
	REQUIRE(absent.has_value());
	CHECK_FALSE(*absent);
}
