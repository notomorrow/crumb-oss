// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/IO/File.hpp>

#include <Shared/TempPath.hpp>

#include <filesystem>
#include <thread>

namespace {

using namespace CR;

} // namespace

TEST_CASE("Opening a missing file for reading fails with a message")
{
	TempPath path("missing");
	File file;

	const Result<> result = file.Open(path.View(), File::EModType::Read, File::EDataType::Text);

	CHECK(!result);
	CHECK(!result.error().Message().IsEmpty());
	CHECK(!file.IsFileOpen());
}

TEST_CASE("Calls on a file that is not open fail instead of crashing")
{
	File file;

	CHECK(!file.Write("text"));
	CHECK(!file.Flush());
	CHECK(!file.GetFileSize());
	CHECK(!file.Read<char>());
	CHECK(!file.SeekToEnd());
}

TEST_CASE("Text written to a file reads back whole")
{
	TempPath path("text");

	{
		File file;
		REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Text));
		CHECK(file.WriteMulti("value ", 42, ' ', -7, '\n'));
	}

	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Read, File::EDataType::Text));

	const Result<String> text = file.ReadString();
	REQUIRE(text);
	CHECK(text->View() == StringView("value 42 -7\n"));
}

TEST_CASE("Binary writes keep their bytes and a read fills a span")
{
	TempPath path("binary");
	const uint32 values[] = {1, 0x01020304, 0xFFFFFFFF};

	{
		File file;
		REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Binary));
		REQUIRE(file.Write(values[0]));
		REQUIRE(file.WriteRaw(values + 1, sizeof(uint32) * 2));
		REQUIRE(file.Flush());
	}

	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Read, File::EDataType::Binary));

	const Result<uint64> size = file.GetFileSize();
	REQUIRE(size);
	CHECK(*size == sizeof(values));

	uint32 buffer[8] = {};
	const Result<Span<uint32>> read = file.Read(Span<uint32>(buffer, 8));
	REQUIRE(read);
	REQUIRE(read->Size() == 3);
	CHECK(buffer[0] == 1);
	CHECK(buffer[1] == 0x01020304);
	CHECK(buffer[2] == 0xFFFFFFFF);
}

TEST_CASE("A whole-file read returns every item and the size does not move the position")
{
	TempPath path("whole");
	const uint16 values[] = {10, 20, 30, 40};

	{
		File file;
		REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Binary));
		REQUIRE(file.WriteRaw(values, sizeof(values)));
	}

	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Read, File::EDataType::Binary));
	REQUIRE(file.SeekBy(2));
	REQUIRE(file.GetFileSize());

	const Result<uint64> position = file.GetPosition();
	REQUIRE(position);
	CHECK(*position == 2);

	const Result<Array<uint16>> items = file.Read<uint16>();
	REQUIRE(items);
	REQUIRE(items->Size() == 3);
	CHECK((*items)[0] == 20);
	CHECK((*items)[2] == 40);

	REQUIRE(file.SeekTo(0));
	const Result<Array<uint16>> all = file.Read<uint16>();
	REQUIRE(all);
	CHECK(all->Size() == 4);
}

TEST_CASE("Reading the rest of a file opened for writing fails instead of asking for a huge size")
{
	TempPath path("read-past-size");
	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Binary));
	REQUIRE(file.SeekTo(100));

	CHECK_FALSE(file.ReadString().has_value());
	CHECK_FALSE(file.Read<uint32>().has_value());
}

TEST_CASE("ReadLine with a small buffer splits long lines into pieces and adds no empty lines")
{
	TempPath path("short-lines");

	{
		File file;
		REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Binary));
		REQUIRE(file.Write("abc\nxyz\nabcdef\na\rb\r\n"));
	}

	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Read, File::EDataType::Binary));

	char buffer[4];
	StringView line;
	bool ended = false;
	Array<String> pieces;
	Array<bool> ends;

	while (file.ReadLine(Span<char>(buffer, sizeof(buffer)), line, &ended).value_or(false))
	{
		pieces.PushBack(line);
		ends.PushBack(ended);
	}

	REQUIRE(pieces.Size() == 5);
	CHECK(pieces[0] == "abc");
	CHECK(ends[0]);
	CHECK(pieces[1] == "xyz");
	CHECK(ends[1]);
	CHECK(pieces[2] == "abc");
	CHECK_FALSE(ends[2]);
	CHECK(pieces[3] == "def");
	CHECK(ends[3]);
	CHECK(pieces[4] == "a\rb");
	CHECK(ends[4]);
}

TEST_CASE("ReadLine returns each line without its break and false at the end")
{
	TempPath path("lines");

	{
		File file;
		REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Text));
		REQUIRE(file.Write("first\n\nthird"));
	}

	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Read, File::EDataType::Text));

	char buffer[64];
	StringView line;

	REQUIRE(file.ReadLine(Span<char>(buffer, sizeof(buffer)), line).value_or(false));
	CHECK(line == StringView("first"));
	REQUIRE(file.ReadLine(Span<char>(buffer, sizeof(buffer)), line).value_or(false));
	CHECK(line.IsEmpty());
	REQUIRE(file.ReadLine(Span<char>(buffer, sizeof(buffer)), line).value_or(false));
	CHECK(line == StringView("third"));

	const Result<bool> end = file.ReadLine(Span<char>(buffer, sizeof(buffer)), line);
	REQUIRE(end);
	CHECK(!*end);
}

TEST_CASE("The destructor closes the file so it can be removed and reopened")
{
	TempPath path("closing");

	{
		File file;
		REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Text));
		REQUIRE(file.Write("kept"));
	}

	CHECK(std::filesystem::exists(std::string(path.View().Data(), path.View().Size())));

	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Read, File::EDataType::Text));
	CHECK(file.ReadString()->View() == StringView("kept"));

	REQUIRE(file.Close());
	CHECK(!file.IsFileOpen());
}

TEST_CASE("A moved file keeps the stream and the source closes nothing")
{
	TempPath path("moved");
	File source;
	REQUIRE(source.Open(path.View(), File::EModType::Write, File::EDataType::Text));

	File target(std::move(source));
	CHECK(!source.IsFileOpen());
	CHECK(target.IsFileOpen());
	CHECK(target.Write("ok"));
}

TEST_CASE("The standard streams are open and stay open after Close")
{
	File& output = File::StandardOutput();
	File& error = File::StandardError();

	CHECK(output.IsFileOpen());
	CHECK(error.IsFileOpen());
	CHECK(output.Close());
	CHECK(output.IsFileOpen());
	CHECK(output.Flush());
}

TEST_CASE("Two threads writing whole lines under the lock never mix them")
{
	TempPath path("threads");
	constexpr int kLinesPerThread = 2000;

	{
		File file;
		REQUIRE(file.Open(path.View(), File::EModType::Write, File::EDataType::Text));

		auto write_lines = [&file](char letter) {
			for (int i = 0; i < kLinesPerThread; ++i)
			{
				File::Lock lock(file);
				(void)file.Write(letter);
				(void)file.Write("-line-");
				(void)file.Write(i);
				(void)file.Write(letter);
				(void)file.Write('\n');
			}
		};

		std::thread first(write_lines, 'a');
		std::thread second(write_lines, 'b');
		first.join();
		second.join();
	}

	File file;
	REQUIRE(file.Open(path.View(), File::EModType::Read, File::EDataType::Text));

	char buffer[64];
	StringView line;
	int count = 0;

	while (file.ReadLine(Span<char>(buffer, sizeof(buffer)), line).value_or(false))
	{
		REQUIRE(line.Size() >= 8);
		CHECK(line[0] == line[line.Size() - 1]);
		CHECK(line.Substring(1, 6) == StringView("-line-"));
		++count;
	}

	CHECK(count == kLinesPerThread * 2);
}

TEST_CASE("A path with a null character is refused instead of opening the file before it")
{
	TempPath path("NullFile");
	File created;
	REQUIRE(created.Open(path.View(), File::EModType::Write, File::EDataType::Binary).has_value());
	REQUIRE(created.Close().has_value());

	String with_null(path.View());
	with_null.Append(StringView("\0zzz", 4));
	File file;

	CHECK_FALSE(file.Open(with_null.View(), File::EModType::Read, File::EDataType::Binary).has_value());
	CHECK_FALSE(file.IsFileOpen());
}
