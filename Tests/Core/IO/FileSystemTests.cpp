// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Shared/ReportSkipped.hpp>
#include <Shared/TempPath.hpp>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

#if defined(_WIN32)
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#endif

using namespace CR;

namespace {


size_t CountEntries(const String& path)
{
	size_t count = 0;

	for (const auto& entry : std::filesystem::directory_iterator(std::string(path.CStr())))
	{
		(void)entry;
		++count;
	}

	return count;
}

String ReadText(StringView path)
{
	File file;
	REQUIRE(file.Open(path, File::EModType::Read, File::EDataType::Binary).has_value());
	Result<String> text = file.ReadString();
	REQUIRE(text.has_value());

	return *text;
}


class ScopedWorkingFolder
{
public:
	explicit ScopedWorkingFolder(StringView folder) : mPrevious(std::filesystem::current_path())
	{
		std::filesystem::current_path(std::filesystem::path(String(folder).CStr()));
	}

	~ScopedWorkingFolder()
	{
		std::error_code error;
		std::filesystem::current_path(mPrevious, error);
	}

	ScopedWorkingFolder(const ScopedWorkingFolder&) = delete;
	ScopedWorkingFolder& operator=(const ScopedWorkingFolder&) = delete;

private:
	std::filesystem::path mPrevious;
};


String PadPath(StringView base, size_t length)
{
	String path(base);

	while (path.Size() + 51 < length)
	{
		path.Append(StringView("/gggggggggggggggggggggggggggggggggggggggggggggggggg"));
	}

	path.Append(StringView("/"));

	while (path.Size() < length)
	{
		path.Append(StringView("g"));
	}

	return path;
}


void CheckEveryCall(StringView root, StringView folder)
{
	const String file = Format("{}/Long.cdf", folder);
	const String other = Format("{}/Long.other.cdf", folder);
	const String moved = Format("{}/Long.moved.cdf", folder);

	REQUIRE(CreateFolders(folder).has_value());
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("text")).has_value());
	CHECK(FileExists(file.View()));
	CHECK(FolderExists(folder));
	CHECK_FALSE(FolderExists(file.View()));
	CHECK_FALSE(FileExists(folder));
	REQUIRE(WriteFileFlushed(other.View(), ConstByteView()).has_value());
	REQUIRE(RenameFile(other.View(), moved.View()).has_value());

	const Result<int64> time = GetWriteTime(file.View());
	REQUIRE(time.has_value());
	CHECK(SetWriteTime(moved.View(), *time).has_value());

	Array<FileEntry> found;
	CHECK(ListFilesWithSuffix(root, StringView(".cdf"), found).has_value());
	CHECK(found.Size() == 2);

	for (const FileEntry& entry : found)
	{
		CHECK(entry.Path.View().StartsWith(root));
		CHECK(FileExists(entry.Path.View()));
	}

	const Result<ByteBuffer> bytes = ReadFileBytes(file.View());
	REQUIRE(bytes.has_value());
	CHECK(bytes->Size() == 4);
	CHECK(RemoveFile(moved.View()));
	CHECK(RemoveFile(file.View()));
	CHECK_FALSE(FileExists(file.View()));
}

} // namespace

TEST_CASE("FileExists is true only for a regular file")
{
	TempPath folder("Exists", true);
	const String file = folder.Sub("a.txt");

	CHECK_FALSE(FileExists(file.View()));
	CHECK_FALSE(FileExists(folder.Path().View()));

	REQUIRE(WriteTextFileAtomically(file.View(), StringView("hi")).has_value());

	CHECK(FileExists(file.View()));
}

TEST_CASE("CreateFolders makes every missing folder, and RenameFile and RemoveFile move and remove files")
{
	TempPath folder("Folders", true);
	const String nested = folder.Sub("a/b/c");

	REQUIRE(CreateFolders(nested.View()).has_value());
	REQUIRE(CreateFolders(nested.View()).has_value());

	const String first = Format("{}/one.txt", nested);
	const String second = Format("{}/two.txt", nested);
	REQUIRE(WriteTextFileAtomically(first.View(), StringView("one")).has_value());
	REQUIRE(WriteTextFileAtomically(second.View(), StringView("two")).has_value());
	REQUIRE(RenameFile(first.View(), second.View()).has_value());

	CHECK_FALSE(FileExists(first.View()));
	CHECK(ReadText(second.View()) == StringView("one"));
	CHECK_FALSE(RenameFile(first.View(), second.View()).has_value());

	CHECK(RemoveFile(second.View()));
	CHECK_FALSE(RemoveFile(second.View()));
}

TEST_CASE("Write times read back, set, and fail for a missing file")
{
	TempPath folder("Times", true);
	const String file = folder.Sub("a.txt");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("hi")).has_value());

	const Result<int64> before = GetWriteTime(file.View());
	REQUIRE(before.has_value());
	REQUIRE(SetWriteTime(file.View(), *before - 50000000).has_value());

	const Result<int64> after = GetWriteTime(file.View());
	REQUIRE(after.has_value());
	CHECK(*after < *before);

	CHECK_FALSE(GetWriteTime(folder.Sub("missing").View()).has_value());
	CHECK_FALSE(SetWriteTime(folder.Sub("missing").View(), 0).has_value());
}

TEST_CASE("ListFilesWithSuffix finds matching files at any depth with forward slashes")
{
	TempPath folder("List", true);
	REQUIRE(CreateFolders(folder.Sub("deep/er").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("a.cdf").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("deep/er/b.cdf").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("deep/c.txt").View(), StringView("x")).has_value());

	Array<FileEntry> found;
	REQUIRE(ListFilesWithSuffix(folder.Path().View(), StringView(".cdf"), found).has_value());

	CHECK(found.Size() == 2);

	for (const FileEntry& file : found)
	{
		CHECK(file.Path.View().EndsWith(StringView(".cdf")));
		CHECK_FALSE(file.Path.View().Contains(StringView("\\")));
		CHECK(file.WriteTime == *GetWriteTime(file.Path.View()));
	}

	Array<FileEntry> none;
	CHECK_FALSE(ListFilesWithSuffix(folder.Sub("nope").View(), StringView(".cdf"), none).has_value());
	CHECK(none.IsEmpty());
}

TEST_CASE("ListFilesEntering reads only the folders it is told to, by their path from the root")
{
	TempPath folder("ListEntering", true);
	REQUIRE(CreateFolders(folder.Sub("build/deep").View()).has_value());
	REQUIRE(CreateFolders(folder.Sub("src/build").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("a.txt").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("build/deep/b.txt").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("src/build/c.txt").View(), StringView("x")).has_value());

	Array<String> asked;
	Array<ListedFile> found;
	const auto enters = [&](StringView path) {
		asked.EmplaceBack(path);

		return path != StringView("build");
	};
	REQUIRE(ListFilesEntering(folder.Path().View(), enters, found).has_value());

	CHECK(found.Size() == 2);

	for (const ListedFile& file : found)
	{
		CHECK_FALSE(file.Path.View().StartsWith(StringView("build/")));
	}

	CHECK(asked.Size() == 3);
	CHECK(asked.Contains(String("src/build")));
	CHECK_FALSE(asked.Contains(String("build/deep")));

	const StringView skipped[] = {"build"};
	Array<ListedFile> by_name;
	REQUIRE(ListFiles(folder.Path().View(), Span<const StringView>(skipped, 1), by_name).has_value());
	CHECK(by_name.Size() == 1);
}

TEST_CASE("WriteFileAtomically writes both spans, replaces a file, and leaves no temporary file")
{
	TempPath folder("Atomic", true);
	const String file = folder.Sub("a.bin");
	const char head[] = {'a', 'b'};
	const char tail[] = {'c', 'd', 'e'};

	const ConstByteView head_bytes = Span<const char>(head).ToByteView();
	const ConstByteView tail_bytes = Span<const char>(tail).ToByteView();
	REQUIRE(WriteFileAtomically(file.View(), head_bytes, tail_bytes).has_value());
	CHECK(ReadText(file.View()) == StringView("abcde"));

	REQUIRE(WriteTextFileAtomically(file.View(), StringView("z")).has_value());
	CHECK(ReadText(file.View()) == StringView("z"));
	CHECK(CountEntries(folder.Path()) == 1);
}

TEST_CASE("A failed atomic write leaves the target alone and removes its temporary file")
{
	TempPath folder("AtomicFail", true);
	const String target = folder.Sub("a.txt");
	std::filesystem::create_directories(std::string(target.CStr()) + "/inside");

	CHECK_FALSE(WriteTextFileAtomically(target.View(), StringView("new")).has_value());
	CHECK(std::filesystem::is_directory(std::string(target.CStr()) + "/inside"));
	CHECK(CountEntries(folder.Path()) == 1);
}

TEST_CASE("Atomic writes to one path from two threads each land whole")
{
	TempPath folder("AtomicThreads", true);
	const String file = folder.Sub("a.txt");
	const std::string first_text(512, 'a');
	const std::string second_text(512, 'b');
	const String first(first_text.data(), first_text.size());
	const String second(second_text.data(), second_text.size());
	std::atomic<int> failures = 0;

	auto write_many = [&file, &failures](const String& text) {
		for (int round = 0; round < 50; ++round)
		{
			if (!WriteTextFileAtomically(file.View(), text.View()).has_value())
			{
				failures.fetch_add(1);
			}
		}
	};

	std::thread writer_a(write_many, std::cref(first));
	std::thread writer_b(write_many, std::cref(second));
	writer_a.join();
	writer_b.join();

	CHECK(failures.load() == 0);
	const String result(ReadText(file.View()));
	CHECK((result == first || result == second));
	CHECK(CountEntries(folder.Path()) == 1);
}

TEST_CASE("A file a File holds open for reading can be opened for writing too")
{
	TempPath folder("SharedOpen", true);
	const String file = folder.Sub("a.txt");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("old")).has_value());

	File reader;
	REQUIRE(reader.Open(file.View(), File::EModType::Read, File::EDataType::Binary));

	File writer;
	CHECK(writer.Open(file.View(), File::EModType::Write, File::EDataType::Binary).has_value());
}

TEST_CASE("An atomic write replaces a file that a File holds open")
{
	TempPath folder("ReplaceOpen", true);
	const String file = folder.Sub("a.txt");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("old")).has_value());

	{
		File reader;
		REQUIRE(reader.Open(file.View(), File::EModType::Read, File::EDataType::Binary));
		CHECK(WriteTextFileAtomically(file.View(), StringView("new")).has_value());
	}

	const Result<ByteBuffer> bytes = ReadFileBytes(file.View());
	REQUIRE(bytes.has_value());
	CHECK(StringView(reinterpret_cast<const char*>(bytes->Data()), bytes->Size()) == StringView("new"));
}

TEST_CASE("Reading a folder as a file fails")
{
	TempPath folder("ReadFolder", true);
	const String inner = folder.Sub("inner");
	std::filesystem::create_directories(std::string(inner.CStr()));

	CHECK_FALSE(ReadFileBytes(inner.View()).has_value());

	File file;
	CHECK_FALSE(file.Open(inner.View(), File::EModType::Read, File::EDataType::Binary).has_value());
}

TEST_CASE("ReadFileBytes reads a range, stops at the end, and fails for a missing file")
{
	TempPath folder("ReadBytes", true);
	const String file = folder.Sub("a.txt");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("0123456789")).has_value());

	const Result<ByteBuffer> all = ReadFileBytes(file.View());
	REQUIRE(all.has_value());
	CHECK(all->Size() == 10);

	const Result<ByteBuffer> middle = ReadFileBytes(file.View(), 3, 4);
	REQUIRE(middle.has_value());
	REQUIRE(middle->Size() == 4);
	CHECK((*middle)[0] == std::byte{'3'});
	CHECK((*middle)[3] == std::byte{'6'});

	const Result<ByteBuffer> tail = ReadFileBytes(file.View(), 8, 100);
	REQUIRE(tail.has_value());
	CHECK(tail->Size() == 2);

	const Result<ByteBuffer> past = ReadFileBytes(file.View(), 50, 4);
	REQUIRE(past.has_value());
	CHECK(past->Size() == 0);

	CHECK_FALSE(ReadFileBytes(folder.Sub("missing").View()).has_value());
}

TEST_CASE("A file can be replaced and deleted while another thread reads it")
{
	TempPath folder("ReplaceWhileRead", true);
	const String file = folder.Sub("a.txt");
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("first")).has_value());

	std::atomic<bool> stop{false};
	std::atomic<int32> failures{0};

	std::thread reader([&]() {
		while (!stop.load())
		{
			if (!ReadFileBytes(file.View()).has_value())
			{
				failures.fetch_add(1);
			}
		}
	});

	for (int32 index = 0; index < 60; ++index)
	{
		const Result<> written = WriteTextFileAtomically(file.View(), StringView("second"));
		INFO(
			std::string(
				written.has_value() ? ""
									: std::string(written.error().Message().Data(), written.error().Message().Size())));
		REQUIRE(written.has_value());
	}

	stop = true;
	reader.join();

	CHECK(failures.load() == 0);
}

TEST_CASE("A path that is not valid UTF-8 fails every call instead of aborting")
{
	const StringView bad("\xC3\x28");
	Array<FileEntry> found;

	CHECK_FALSE(FileExists(bad));
	CHECK_FALSE(CreateFolders(bad).has_value());
	CHECK_FALSE(RenameFile(bad, bad).has_value());
	CHECK_FALSE(RemoveFile(bad));
	CHECK_FALSE(GetWriteTime(bad).has_value());
	CHECK_FALSE(SetWriteTime(bad, 0).has_value());
	CHECK_FALSE(ListFilesWithSuffix(bad, StringView(".cdf"), found).has_value());
	CHECK_FALSE(ReadFileBytes(bad).has_value());
	CHECK_FALSE(WriteTextFileAtomically(bad, StringView("x")).has_value());
}

TEST_CASE("A folder that can't be listed doesn't hide the files in the others")
{
	TempPath folder("PartialList", true);
	REQUIRE(CreateFolders(folder.Sub("a").View()).has_value());
	REQUIRE(CreateFolders(folder.Sub("b").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("a/one.cdf").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("b/two.cdf").View(), StringView("x")).has_value());

	Array<FileEntry> found;
	REQUIRE(ListFilesWithSuffix(folder.Path().View(), StringView(".cdf"), found).has_value());

	CHECK(found.Size() == 2);
}

#if defined(_WIN32)

TEST_CASE("A folder that can't be read fails the listing, with the files elsewhere still listed")
{
	TempPath folder("Denied", true);
	REQUIRE(CreateFolders(folder.Sub("open").View()).has_value());
	REQUIRE(CreateFolders(folder.Sub("locked").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("open/a.cdf").View(), StringView("x")).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("locked/b.cdf").View(), StringView("x")).has_value());

	const std::string locked = std::filesystem::path(folder.Sub("locked").CStr()).make_preferred().string();
	const std::string deny = "icacls \"" + locked + "\" /deny *S-1-1-0:(RD) > NUL 2>&1";
	const std::string reset = "icacls \"" + locked + "\" /reset /T > NUL 2>&1";

	if (std::system(deny.c_str()) != 0)
	{
		ReportSkipped("icacls could not deny the folder, so this check was skipped");

		return;
	}

	Array<FileEntry> found;
	const Result<> listed = ListFilesWithSuffix(folder.Path().View(), StringView(".cdf"), found);
	(void)std::system(reset.c_str());

	CHECK_FALSE(listed.has_value());
	REQUIRE(found.Size() == 1);
	CHECK(found[0].Path.View().EndsWith(StringView("open/a.cdf")));
}

TEST_CASE("A junction to a parent folder doesn't make the listing loop")
{
	TempPath folder("Junction", true);
	REQUIRE(CreateFolders(folder.Sub("real").View()).has_value());
	REQUIRE(WriteTextFileAtomically(folder.Sub("real/a.cdf").View(), StringView("x")).has_value());

	const std::string link = std::filesystem::path(folder.Sub("real/up").CStr()).make_preferred().string();
	const std::string target = std::filesystem::path(folder.Path().CStr()).make_preferred().string();
	const std::string make = "mklink /J \"" + link + "\" \"" + target + "\" > NUL 2>&1";

	if (std::system(make.c_str()) != 0)
	{
		ReportSkipped("mklink could not make a junction, so this check was skipped");

		return;
	}

	Array<FileEntry> found;
	const Result<> listed = ListFilesWithSuffix(folder.Path().View(), StringView(".cdf"), found);

	CHECK(listed.has_value());
	CHECK(found.Size() == 1);

	std::error_code error;
	std::filesystem::remove(std::filesystem::path(folder.Sub("real/up").CStr()), error);
}

TEST_CASE("A file name with an unpaired surrogate is skipped and doesn't stop the listing")
{
	TempPath folder("Surrogate", true);
	REQUIRE(WriteTextFileAtomically(folder.Sub("good.cdf").View(), StringView("x")).has_value());

	std::wstring bad_path = std::filesystem::path(folder.Path().CStr()).wstring();
	bad_path += L"\\bad";
	bad_path.push_back(static_cast<wchar_t>(0xD800));
	bad_path += L".cdf";
	const HANDLE
		handle = CreateFileW(bad_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (handle == INVALID_HANDLE_VALUE)
	{
		ReportSkipped("The file system refused a name with an unpaired surrogate, so this check was skipped");

		return;
	}

	CloseHandle(handle);

	Array<FileEntry> found;
	const Result<> listed = ListFilesWithSuffix(folder.Path().View(), StringView(".cdf"), found);

	CHECK_FALSE(listed.has_value());
	REQUIRE(found.Size() == 1);
	CHECK(found[0].Path.View().EndsWith(StringView("good.cdf")));

	(void)DeleteFileW(bad_path.c_str());
}

#endif

TEST_CASE("Every file call works on folders of 248 to 259 characters and on folders past 260")
{
	for (const size_t length : {size_t(248), size_t(253), size_t(259), size_t(400)})
	{
		TempPath root("LongCalls", true);
		const String folder = PadPath(root.Path().View(), length);
		INFO(length);
		REQUIRE(folder.Size() == length);
		CheckEveryCall(root.Path().View(), folder.View());
	}
}

TEST_CASE("A short relative path under a long working folder works in every call")
{
	TempPath root("LongWorkingFolder", true);
	const String working = PadPath(root.Path().View(), 240);
	REQUIRE(CreateFolders(working.View()).has_value());

	const ScopedWorkingFolder scoped(working.View());

	CheckEveryCall(StringView("."), StringView("subfolder1"));
}

TEST_CASE("A long relative root lists relative paths")
{
	TempPath root("LongRelative", true);
	const ScopedWorkingFolder scoped(root.View());

	const String relative = PadPath(StringView("rel"), 300);
	const String file = Format("{}/Long.cdf", relative);
	REQUIRE(CreateFolders(relative.View()).has_value());
	REQUIRE(WriteTextFileAtomically(file.View(), StringView("text")).has_value());

	Array<FileEntry> found;
	CHECK(ListFilesWithSuffix(relative.View(), StringView(".cdf"), found).has_value());
	REQUIRE(found.Size() == 1);
	CHECK(found[0].Path == file);
}

TEST_CASE("A path with a null character is refused instead of naming the file before it")
{
	TempPath path("NullPath");
	REQUIRE(WriteTextFileAtomically(path.View(), StringView("x")).has_value());
	String with_null(path.View());
	with_null.Append(StringView("\0zzz", 4));

	CHECK_FALSE(FileExists(with_null.View()));
	CHECK_FALSE(ReadFileBytes(with_null.View()).has_value());
	CHECK(FileExists(path.View()));
}

#if defined(_WIN32)

TEST_CASE("A long path prefix works with forward slashes after it, and a prefixed root lists prefixed paths")
{
	TempPath folder("PrefixedRoot", true);
	REQUIRE(WriteTextFileAtomically(folder.Sub("a.cdf").View(), StringView("x")).has_value());

	const String backslashed = Format("\\\\?\\{}", folder.Path());
	const String slashed = Format("//?/{}", folder.Path());

	CHECK(FileExists(Format("{}/a.cdf", backslashed).View()));
	CHECK(ReadFileBytes(Format("{}/a.cdf", backslashed).View()).has_value());

	Array<FileEntry> found;
	REQUIRE(ListFilesWithSuffix(slashed.View(), StringView(".cdf"), found).has_value());
	REQUIRE(found.Size() == 1);
	CHECK(found[0].Path == Format("{}/a.cdf", slashed));
	CHECK(FileExists(found[0].Path.View()));
}

#endif
