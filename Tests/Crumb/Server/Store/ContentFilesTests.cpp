// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileSystem.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>
#include <Crumb/Server/Store/ContentFiles.hpp>

#include "StoreTestSupport.hpp"

#include <Shared/SameBytes.hpp>
#include <Shared/TempPath.hpp>

using namespace CR;

namespace {


ByteBuffer MakeMixedFileBytes(size_t size, uint64 seed)
{
	ByteBuffer bytes = MakeRandomBytes(size, seed);

	for (size_t offset = size / 2 + 32; offset < size; offset += 64)
	{
		bytes.Fill(size - offset < 32 ? size - offset : 32, offset, std::byte{0});
	}

	return bytes;
}


ByteBuffer InsertBytes(ConstByteView bytes, size_t offset, ConstByteView insert)
{
	ByteBuffer joined;
	joined.SetCapacity(bytes.Size() + insert.Size());
	joined.InsertRaw(bytes.Data(), offset);
	joined.InsertRaw(insert.Data(), insert.Size());
	joined.InsertRaw(bytes.Data() + offset, bytes.Size() - offset);

	return joined;
}


void CheckLoads(ChunkStore& store, const ChunkedContent& content, StringView path, ConstByteView bytes, TaskSystem* tasks)
{
	REQUIRE(LoadContent(store, content, path, tasks).has_value());
	Result<ByteBuffer> loaded = ReadFileBytes(path);
	REQUIRE(loaded.has_value());
	CHECK(SameBytes(loaded->ToByteView(), bytes));
}

} // namespace

TEST_CASE("ContentFiles: a 48 MiB file stores once, stores an insert as a few chunks and loads back exactly")
{
	const TempPath folder("StoreContentLarge", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Sub("Chunks").View()).has_value());
	TaskSystem tasks(TaskSystemDesc{4, 1, 0});

	const ByteBuffer bytes = MakeMixedFileBytes(48 * kMiB, 7);
	const String path = folder.Sub("Original.bin");
	REQUIRE(WriteFileFlushed(path.View(), bytes.ToByteView()).has_value());

	StoreContentStats first_stats;
	Result<ChunkedContent> first = StoreContent(store, path.View(), &tasks, &first_stats);
	REQUIRE(first.has_value());
	CHECK(first->Id == HashContent(bytes.ToByteView()));
	CHECK(first->Size == bytes.Size());
	CHECK(first_stats.NumChunks == first->Chunks.Size());
	CHECK(first_stats.NumChunks > 20);
	CHECK(first_stats.NumChunksWritten == first_stats.NumChunks);
	CHECK(first_stats.ChunkBytesWritten == bytes.Size());
	CHECK(first_stats.StoredBytesWritten < bytes.Size() * 4 / 5);

	StoreContentStats second_stats;
	Result<ChunkedContent> second = StoreContent(store, path.View(), &tasks, &second_stats);
	REQUIRE(second.has_value());
	CHECK(second->Id == first->Id);
	CHECK(second_stats.NumChunks == first_stats.NumChunks);
	CHECK(second_stats.NumChunksWritten == 0);

	const ByteBuffer inserted = MakeRandomBytes(1 * kKiB, 8);
	const ByteBuffer edited = InsertBytes(bytes.ToByteView(), 100 * kKiB, inserted.ToByteView());
	const String edited_path = folder.Sub("Edited.bin");
	REQUIRE(WriteFileFlushed(edited_path.View(), edited.ToByteView()).has_value());

	StoreContentStats edited_stats;
	Result<ChunkedContent> edited_content = StoreContent(store, edited_path.View(), &tasks, &edited_stats);
	REQUIRE(edited_content.has_value());
	CHECK(edited_content->Id == HashContent(edited.ToByteView()));
	CHECK(edited_stats.NumChunksWritten >= 1);
	CHECK(edited_stats.NumChunksWritten <= 3);
	CHECK(edited_stats.StoredBytesWritten < 16 * kMiB);

	CheckLoads(store, *first, folder.Sub("Loaded.bin").View(), bytes.ToByteView(), &tasks);
	CheckLoads(store, *edited_content, folder.Sub("LoadedEdited.bin").View(), edited.ToByteView(), nullptr);
	CheckLoads(store, *first, edited_path.View(), bytes.ToByteView(), &tasks);

	tasks.Stop();
}

TEST_CASE("ContentFiles: empty and small files store as one chunk and load back, with or without tasks")
{
	const TempPath folder("StoreContentSmall", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Sub("Chunks").View()).has_value());

	const ByteBuffer small = MakeRandomBytes(5000, 9);
	const ByteBuffer empty;
	const ByteBuffer one_window = MakeMixedFileBytes(3 * kMiB, 10);

	for (const ByteBuffer* bytes : {&small, &empty, &one_window})
	{
		CAPTURE(bytes->Size());
		const String path = folder.Sub("Input.bin");
		REQUIRE(WriteFileFlushed(path.View(), bytes->ToByteView()).has_value());

		StoreContentStats stats;
		Result<ChunkedContent> content = StoreContent(store, path.View(), nullptr, &stats);
		REQUIRE(content.has_value());
		CHECK(stats.NumChunksWritten == stats.NumChunks);

		if (bytes->Size() < 256 * kKiB)
		{
			REQUIRE(content->Chunks.Size() == 1);
			CHECK(content->Chunks[0].Hash == content->Id);
		}

		CheckLoads(store, *content, folder.Sub("Nested/Folder/Output.bin").View(), bytes->ToByteView(), nullptr);
	}
}

TEST_CASE("ContentFiles: LoadContent refuses a content it can't assemble and leaves the path as it was")
{
	const TempPath folder("StoreContentRefuse", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Sub("Chunks").View()).has_value());
	TaskSystem tasks(TaskSystemDesc{2, 1, 0});

	const ByteBuffer bytes = MakeRandomBytes(6 * kMiB, 11);
	const String path = folder.Sub("Input.bin");
	REQUIRE(WriteFileFlushed(path.View(), bytes.ToByteView()).has_value());

	Result<ChunkedContent> content = StoreContent(store, path.View(), &tasks);
	REQUIRE(content.has_value());
	REQUIRE(content->Chunks.Size() > 2);

	const String target = folder.Sub("Target.bin");
	const ByteBuffer previous = MakeRandomBytes(100, 12);
	REQUIRE(WriteFileFlushed(target.View(), previous.ToByteView()).has_value());

	const auto check_refused = [&](const ChunkedContent& bad) {
		CHECK_FALSE(LoadContent(store, bad, target.View(), &tasks).has_value());
		Result<ByteBuffer> kept = ReadFileBytes(target.View());
		REQUIRE(kept.has_value());
		CHECK(SameBytes(kept->ToByteView(), previous.ToByteView()));
	};

	ChunkedContent wrong_id = *content;
	wrong_id.Id = HashContent(previous.ToByteView());
	check_refused(wrong_id);

	ChunkedContent gap = *content;
	gap.Chunks.EraseAt(1);
	check_refused(gap);

	ChunkedContent wrong_size = *content;
	wrong_size.Size += 1;
	check_refused(wrong_size);

	ChunkedContent empty_list = *content;
	empty_list.Chunks.Clear();
	check_refused(empty_list);

	REQUIRE(*store.Remove(content->Chunks.Back().Hash));
	check_refused(*content);

	Array<ListedFile> files;
	REQUIRE(ListFiles(folder.Path().View(), {}, files).has_value());

	for (const ListedFile& file : files)
	{
		CHECK_FALSE(file.Path.View().EndsWith(".tmp"));
	}

	tasks.Stop();
}
