// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/File.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Common/Content/ChunkFile.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include "ContentTestData.hpp"

#include <Shared/SameBytes.hpp>
#include <Shared/TempPath.hpp>

#include <thread>

using namespace CR;

namespace {

void WriteBytes(StringView path, ConstByteView bytes)
{
	File file;
	REQUIRE(file.Open(path, File::EModType::Write, File::EDataType::Binary).has_value());
	REQUIRE(file.WriteRaw(bytes.Data(), bytes.Size()).has_value());
	REQUIRE(file.Close().has_value());
}

void CheckSameContent(const ChunkedContent& a, const ChunkedContent& b)
{
	CHECK(a.Id == b.Id);
	CHECK(a.Size == b.Size);
	REQUIRE(a.Chunks.Size() == b.Chunks.Size());

	for (size_t index = 0; index < a.Chunks.Size(); ++index)
	{
		CAPTURE(index);
		CHECK(a.Chunks[index] == b.Chunks[index]);
	}
}

} // namespace

TEST_CASE("Chunking a file gives the same content as chunking its bytes in memory")
{
	const TempPath path("chunk_file");
	const ByteBuffer bytes = MakeRandomBytes(kChunkFileWindowSize + 9 * kMiB + 17, 41);
	WriteBytes(path.View(), bytes.ToByteView());

	Result<ChunkedContent> in_memory = ChunkBytes(bytes.ToByteView());
	REQUIRE(in_memory.has_value());

	Result<ChunkedContent> serial = ChunkFile(path.View());
	REQUIRE(serial.has_value());
	CheckSameContent(*serial, *in_memory);

	TaskSystem tasks(TaskSystemDesc{4, 1, 0});
	ByteBuffer joined;
	joined.SetCapacity(bytes.Size());

	Result<ChunkedContent> parallel = ChunkFile(
		path.View(),
		{},
		&tasks,
		[&joined](const ContentChunk& chunk, ConstByteView chunk_bytes) -> Result<> {
			CHECK(chunk.Offset == joined.Size());
			joined.InsertRaw(chunk_bytes.Data(), chunk_bytes.Size());

			return {};
		});

	tasks.Stop();
	REQUIRE(parallel.has_value());
	CheckSameContent(*parallel, *in_memory);
	CHECK(SameBytes(joined.ToByteView(), bytes.ToByteView()));
}

TEST_CASE("Chunking an empty or small file gives one chunk named by the content id")
{
	const TempPath empty_path("chunk_empty_file");
	WriteBytes(empty_path.View(), {});

	Result<ChunkedContent> empty = ChunkFile(empty_path.View());
	REQUIRE(empty.has_value());
	CHECK(empty->Size == 0);
	REQUIRE(empty->Chunks.Size() == 1);
	CHECK(empty->Id == HashContent({}));
	CHECK(empty->Chunks[0].Hash == empty->Id);

	const TempPath small_path("chunk_small_file");
	const ByteBuffer bytes = MakeRandomBytes(1000, 42);
	WriteBytes(small_path.View(), bytes.ToByteView());

	Result<ChunkedContent> small = ChunkFile(small_path.View());
	REQUIRE(small.has_value());
	REQUIRE(small->Chunks.Size() == 1);
	CHECK(small->Id == HashContent(bytes.ToByteView()));
	CHECK(small->Chunks[0].Hash == small->Id);
}

TEST_CASE("Chunking a file stops at the first error from the callback, and a missing file is an error")
{
	const TempPath path("chunk_file_error");
	const ByteBuffer bytes = MakeRandomBytes(8 * kMiB, 43);
	WriteBytes(path.View(), bytes.ToByteView());
	size_t num_calls = 0;

	Result<ChunkedContent> content =
		ChunkFile(path.View(), {}, nullptr, [&num_calls](const ContentChunk&, ConstByteView) -> Result<> {
			++num_calls;

			return Error("Upload failed");
		});

	CHECK_FALSE(content.has_value());
	CHECK(num_calls == 1);

	const TempPath missing("chunk_missing_file");
	CHECK_FALSE(ChunkFile(missing.View()).has_value());
}

TEST_CASE("Chunking a large file on separate threads produces the same content")
{
	const TempPath path("chunk_file_window");
	const ByteBuffer bytes = MakeRandomBytes(kChunkFileWindowSize + 3 * kMiB, 43);
	WriteBytes(path.View(), bytes.ToByteView());

	Array<ContentHash> ids;

	for (int32 pass = 0; pass < 3; ++pass)
	{
		std::thread chunker([&path, &ids] {
			Result<ChunkedContent> content = ChunkFile(path.View());

			if (content.has_value())
			{
				ids.PushBack(content->Id);
			}
		});
		chunker.join();
	}

	REQUIRE(ids.Size() == 3);
	CHECK(ids[0] == ids[1]);
	CHECK(ids[1] == ids[2]);
}
