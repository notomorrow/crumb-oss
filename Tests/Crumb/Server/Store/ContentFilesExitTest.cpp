// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>
#include <Crumb/Server/Store/ContentFiles.hpp>

#include "StoreTestSupport.hpp"

#include <Shared/Environment.hpp>
#include <Shared/ReportSkipped.hpp>
#include <Shared/SameBytes.hpp>

#if !defined(_WIN32)
#	include <sys/resource.h>
#endif

#include <chrono>
#include <cstdio>
#include <string>

using namespace CR;

namespace {

constexpr size_t kBlockSize = 16 * kMiB;


ByteBuffer MakeBlock(uint64 index, size_t size)
{
	return index % 2 == 0 ? MakeRandomBytes(size, 5000 + index) : MakeHalfCompressibleBytes(size, 5000 + index);
}


Result<> WriteGeneratedFile(StringView path, uint64 size, uint64 insert_offset, ConstByteView insert)
{
	File file;
	CR_TRY(file.Open(path, File::EModType::Write, File::EDataType::Binary));

	for (uint64 offset = 0, index = 0; offset < size; offset += kBlockSize, ++index)
	{
		const ByteBuffer block = MakeBlock(index, static_cast<size_t>(size - offset < kBlockSize ? size - offset : kBlockSize));

		if (!insert.IsEmpty() && insert_offset >= offset && insert_offset < offset + block.Size())
		{
			const size_t split = static_cast<size_t>(insert_offset - offset);
			CR_TRY(file.WriteRaw(block.Data(), split));
			CR_TRY(file.WriteRaw(insert.Data(), insert.Size()));
			CR_TRY(file.WriteRaw(block.Data() + split, block.Size() - split));
		}
		else
		{
			CR_TRY(file.WriteRaw(block.Data(), block.Size()));
		}
	}

	return file.Close();
}


Result<bool> SameFiles(StringView a, StringView b)
{
	CR_TRY_ASSIGN(const uint64 size, GetFileSize(a));
	CR_TRY_ASSIGN(const uint64 other_size, GetFileSize(b));

	if (size != other_size)
	{
		return false;
	}

	for (uint64 offset = 0; offset < size; offset += kBlockSize)
	{
		CR_TRY_ASSIGN(const ByteBuffer a_bytes, ReadFileBytes(a, offset, kBlockSize));
		CR_TRY_ASSIGN(const ByteBuffer b_bytes, ReadFileBytes(b, offset, kBlockSize));

		if (!SameBytes(a_bytes.ToByteView(), b_bytes.ToByteView()))
		{
			return false;
		}
	}

	return true;
}


double PeakMiB()
{
#if defined(_WIN32)
	return 0.0;
#else
	rusage usage{};
	getrusage(RUSAGE_SELF, &usage);

#	if defined(__APPLE__)
	return static_cast<double>(usage.ru_maxrss) / (1024.0 * 1024.0);
#	else
	return static_cast<double>(usage.ru_maxrss) / 1024.0;
#	endif
#endif
}


class StepTimer
{
public:
	explicit StepTimer(const char* name) : mName(name), mStart(std::chrono::steady_clock::now()) {}

	~StepTimer()
	{
		const double seconds =
			std::chrono::duration<double>(std::chrono::steady_clock::now() - mStart).count();
		std::printf("[exit] %-28s %8.1f s   peak RSS %7.1f MiB\n", mName, seconds, PeakMiB());
		std::fflush(stdout);
	}

private:
	const char* mName;
	std::chrono::steady_clock::time_point mStart;
};

void PrintStats(const char* name, const StoreContentStats& stats)
{
	std::printf(
		"[exit] %s: %llu chunks, %llu written, %.2f MiB of chunks, %.2f MiB stored\n",
		name,
		static_cast<unsigned long long>(stats.NumChunks),
		static_cast<unsigned long long>(stats.NumChunksWritten),
		static_cast<double>(stats.ChunkBytesWritten) / kMiB,
		static_cast<double>(stats.StoredBytesWritten) / kMiB);
	std::fflush(stdout);
}

} // namespace



TEST_CASE("ContentFiles: exit test, a generated file of many GiB stores, dedupes and loads back" * doctest::skip())
{
	const std::string root = GetEnvironmentValue("CR_STORE_EXIT_ROOT");
	const std::string size_text = GetEnvironmentValue("CR_STORE_EXIT_MIB");

	if (root.empty() || size_text.empty())
	{
		ReportSkipped("Set CR_STORE_EXIT_ROOT and CR_STORE_EXIT_MIB to run the exit test");

		return;
	}

	const uint64 size = std::stoull(size_text) * kMiB;
	const String folder(StringView(root.data(), root.size()));
	const String original = Format("{}/Original.bin", folder);
	const String edited = Format("{}/Edited.bin", folder);
	const String loaded = Format("{}/Loaded.bin", folder);
	const ByteBuffer insert = MakeRandomBytes(1 * kKiB, 6);

	ChunkStore store;
	REQUIRE(store.Open(Format("{}/Chunks", folder).View()).has_value());
	TaskSystem tasks;

	{
		StepTimer timer("generate original");
		REQUIRE(WriteGeneratedFile(original.View(), size, 0, {}).has_value());
	}

	ChunkedContent content;

	{
		StepTimer timer("store original");
		StoreContentStats stats;
		Result<ChunkedContent> stored = StoreContent(store, original.View(), &tasks, &stats);
		REQUIRE(stored.has_value());
		content = std::move(*stored);
		PrintStats("first store", stats);
		CHECK(stats.NumChunksWritten == stats.NumChunks);
	}

	{
		StepTimer timer("store original again");
		StoreContentStats stats;
		Result<ChunkedContent> stored = StoreContent(store, original.View(), &tasks, &stats);
		REQUIRE(stored.has_value());
		PrintStats("second store", stats);
		CHECK(stored->Id == content.Id);
		CHECK(stats.NumChunksWritten == 0);
	}

	{
		StepTimer timer("load original");
		REQUIRE(LoadContent(store, content, loaded.View(), &tasks).has_value());
	}

	{
		StepTimer timer("compare original");
		const Result<bool> same = SameFiles(original.View(), loaded.View());
		REQUIRE(same.has_value());
		CHECK(*same);
		std::printf("[exit] loaded file identical: %s\n", *same ? "yes" : "NO");
	}

	(void)RemoveFile(loaded.View());

	{
		StepTimer timer("generate edited");
		REQUIRE(WriteGeneratedFile(edited.View(), size, 100 * kKiB, insert.ToByteView()).has_value());
	}

	ChunkedContent edited_content;

	{
		StepTimer timer("store edited");
		StoreContentStats stats;
		Result<ChunkedContent> stored = StoreContent(store, edited.View(), &tasks, &stats);
		REQUIRE(stored.has_value());
		edited_content = std::move(*stored);
		PrintStats("edited store", stats);
		CHECK(stats.StoredBytesWritten < 16 * kMiB);
	}

	(void)RemoveFile(original.View());

	{
		StepTimer timer("load edited");
		REQUIRE(LoadContent(store, edited_content, loaded.View(), &tasks).has_value());
	}

	{
		StepTimer timer("compare edited");
		const Result<bool> same = SameFiles(edited.View(), loaded.View());
		REQUIRE(same.has_value());
		CHECK(*same);
		std::printf("[exit] loaded edited file identical: %s\n", *same ? "yes" : "NO");
	}

	{
		StepTimer timer("verify store");
		Result<ChunkStoreVerifyStats> verified = store.Verify([](const StoredChunkInfo&, const Error&) {});
		REQUIRE(verified.has_value());
		std::printf(
			"[exit] verify: %llu chunks, %llu bad, %.2f MiB stored\n",
			static_cast<unsigned long long>(verified->NumChunks),
			static_cast<unsigned long long>(verified->NumBad),
			static_cast<double>(verified->StoredBytes) / kMiB);
		CHECK(verified->NumBad == 0);
	}

	tasks.Stop();
}
