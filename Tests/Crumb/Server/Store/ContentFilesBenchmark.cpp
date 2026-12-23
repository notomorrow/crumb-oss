// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>
#include <Crumb/Server/Store/ContentFiles.hpp>

#include "StoreTestSupport.hpp"

#include <Shared/TempPath.hpp>

#include <chrono>
#include <cstdio>

using namespace CR;

namespace {


constexpr size_t kBenchmarkChunks = 20000;
constexpr size_t kBenchmarkChunkSize = 2 * kKiB;


double SecondsSince(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void PrintBenchmark(const char* name, double seconds, const StoreContentStats& stats)
{
	std::printf(
		"[bench] %-36s %7.3f s   %llu chunks, %llu written\n",
		name,
		seconds,
		static_cast<unsigned long long>(stats.NumChunks),
		static_cast<unsigned long long>(stats.NumChunksWritten));
	std::fflush(stdout);
}

} // namespace



TEST_CASE("ContentFiles: benchmark, storing 20000 chunks of 2 KiB" * doctest::skip())
{
	const TempPath folder("StoreSmallChunkBenchmark", true);
	TaskSystem tasks;

	{
		ChunkStore store;
		REQUIRE(store.Open(folder.Sub("OneFileChunks").View()).has_value());

		const String path = folder.Sub("OneFile.bin");
		const ByteBuffer bytes = MakeRandomBytes(kBenchmarkChunks * kBenchmarkChunkSize, 11);
		REQUIRE(WriteFileFlushed(path.View(), bytes.ToByteView()).has_value());

		ChunkerSettings settings;
		settings.MinSize = 1 * kKiB;
		settings.AverageSize = 2 * kKiB;
		settings.MaxSize = 4 * kKiB;

		for (const char* name : {"one 40 MiB file, first store", "one 40 MiB file, second store"})
		{
			StoreContentStats stats;
			const auto start = std::chrono::steady_clock::now();
			REQUIRE(StoreContent(store, path.View(), &tasks, &stats, settings).has_value());
			REQUIRE(store.Sync().has_value());
			PrintBenchmark(name, SecondsSince(start), stats);
		}
	}

	{
		ChunkStore store;
		REQUIRE(store.Open(folder.Sub("ManyFilesChunks").View()).has_value());
		REQUIRE(CreateFolders(folder.Sub("Files").View()).has_value());

		Array<String> paths;

		for (size_t index = 0; index < kBenchmarkChunks; ++index)
		{
			paths.PushBack(Format("{}/{}.bin", folder.Sub("Files"), index));
			const ByteBuffer bytes = MakeRandomBytes(kBenchmarkChunkSize, 100000 + index);
			REQUIRE(WriteFileFlushed(paths.Back().View(), bytes.ToByteView()).has_value());
		}

		for (const char* name : {"20000 files of 2 KiB, first store", "20000 files of 2 KiB, second store"})
		{
			StoreContentStats total;
			const auto start = std::chrono::steady_clock::now();

			for (const String& path : paths)
			{
				StoreContentStats stats;
				REQUIRE(StoreContent(store, path.View(), &tasks, &stats).has_value());
				total.NumChunks += stats.NumChunks;
				total.NumChunksWritten += stats.NumChunksWritten;
			}

			REQUIRE(store.Sync().has_value());
			PrintBenchmark(name, SecondsSince(start), total);
		}
	}

	{
		ChunkStore store;
		REQUIRE(store.Open(folder.Sub("PutChunks").View()).has_value());

		Array<TestChunk> chunks;

		for (size_t index = 0; index < kBenchmarkChunks; ++index)
		{
			chunks.PushBack(MakeTestChunk(MakeRandomBytes(kBenchmarkChunkSize, 200000 + index)));
		}

		StoreContentStats stats;
		stats.NumChunks = chunks.Size();
		const auto start = std::chrono::steady_clock::now();

		for (const TestChunk& chunk : chunks)
		{
			REQUIRE(PutTestChunk(store, chunk).has_value());
			++stats.NumChunksWritten;
		}

		REQUIRE(store.Sync().has_value());
		PrintBenchmark("20000 Puts, one thread", SecondsSince(start), stats);

		ChunkStore batched_store;
		REQUIRE(batched_store.Open(folder.Sub("PutManyChunks").View()).has_value());

		Array<ChunkToPut> puts;
		Array<bool> written;
		StoreContentStats batched_stats;
		batched_stats.NumChunks = chunks.Size();
		const auto batched_start = std::chrono::steady_clock::now();

		for (size_t first = 0; first < chunks.Size(); first += 1024)
		{
			puts.Clear();

			for (size_t index = first; index < chunks.Size() && index < first + 1024; ++index)
			{
				ChunkToPut& put = puts.EmplaceBack();
				put.Hash = chunks[index].Hash;
				put.Codec = chunks[index].Encoded.Codec;
				put.Encoded = chunks[index].Encoded.Bytes.ToByteView();
				put.Size = static_cast<uint32>(chunks[index].Bytes.Size());
			}

			REQUIRE(batched_store.PutMany(puts, written).has_value());

			for (const bool chunk_written : written)
			{
				batched_stats.NumChunksWritten += chunk_written ? 1 : 0;
			}
		}

		REQUIRE(batched_store.Sync().has_value());
		PrintBenchmark("20000 chunks, PutMany of 1024", SecondsSince(batched_start), batched_stats);
	}
}
