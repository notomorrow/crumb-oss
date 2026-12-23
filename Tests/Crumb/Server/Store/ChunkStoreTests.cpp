// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>
#include <Crumb/Server/Store/LooseChunkFile.hpp>

#include "StoreTestSupport.hpp"

#include <Shared/SameBytes.hpp>
#include <Shared/TempPath.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>

using namespace CR;

namespace {


Array<TestChunk> MakeMixedChunks()
{
	Array<TestChunk> chunks;
	chunks.PushBack(MakeTestChunk(ByteBuffer()));
	chunks.PushBack(MakeTestChunk(MakeRandomBytes(100, 1)));
	chunks.PushBack(MakeTestChunk(MakeRandomBytes(ChunkStore::kSmallChunkLimit - 1, 2)));
	chunks.PushBack(MakeTestChunk(MakeRandomBytes(ChunkStore::kSmallChunkLimit, 3)));
	chunks.PushBack(MakeTestChunk(MakeHalfCompressibleBytes(1 * kMiB, 4)));
	chunks.PushBack(MakeTestChunk(ByteBuffer(96 * kKiB, true)));
	chunks.PushBack(MakeTestChunk(MakeRandomBytes(4 * kMiB, 5)));

	return chunks;
}


template <typename T>
bool IsMissing(const Result<Optional<T>>& got)
{
	return got.has_value() && !got->HasValue();
}


ChunkToPut MakeChunkToPut(const TestChunk& chunk)
{
	ChunkToPut put;
	put.Hash = chunk.Hash;
	put.Codec = chunk.Encoded.Codec;
	put.Encoded = chunk.Encoded.Bytes.ToByteView();
	put.Size = static_cast<uint32>(chunk.Bytes.Size());

	return put;
}


int64 StaleAgeTicks()
{
	const auto age = std::chrono::seconds(ChunkStore::kStaleTemporarySeconds + 60);

	return std::chrono::duration_cast<std::filesystem::file_time_type::duration>(age).count();
}

bool IsStoredLoose(const TestChunk& chunk)
{
	return chunk.Encoded.Bytes.Size() >= ChunkStore::kSmallChunkLimit;
}


size_t CountChunks(ChunkStore& store)
{
	HashSet<ContentHash> seen;
	size_t count = 0;

	Result<> walked = store.ForEachChunk([&](const StoredChunkInfo& chunk) -> Result<> {
		CHECK(seen.Insert(chunk.Hash));
		++count;

		return {};
	});

	CHECK(walked.has_value());

	return count;
}


Array<ListedFile> ListChunkFiles(const ChunkStore& store)
{
	Array<ListedFile> files;
	Array<ListedFile> chunk_files;
	CHECK(ListFiles(store.GetFolder(), {}, files).has_value());

	for (ListedFile& file : files)
	{
		if (!file.Path.View().StartsWith(ChunkStore::kSmallDatabaseName))
		{
			chunk_files.PushBack(std::move(file));
		}
	}

	return chunk_files;
}

} // namespace

TEST_CASE("ChunkStore: chunks round-trip on both sides of the small chunk limit")
{
	const TempPath folder("StoreRoundTrip", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Sub("Chunks").View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();
	CHECK(chunks[4].Encoded.Codec == EChunkCodec::Zstd);
	CHECK(chunks[5].Encoded.Codec == EChunkCodec::Zstd);
	CHECK_FALSE(IsStoredLoose(chunks[5]));

	for (const TestChunk& chunk : chunks)
	{
		CAPTURE(chunk.Bytes.Size());
		CHECK(*store.Has(chunk.Hash) == false);
		REQUIRE(*PutTestChunk(store, chunk) == true);
		CHECK(*store.Has(chunk.Hash));
		CHECK(FileExists(store.GetLoosePath(chunk.Hash).View()) == IsStoredLoose(chunk));

		Result<Optional<StoredChunk>> stored = store.Get(chunk.Hash);
		REQUIRE(stored.has_value());
		REQUIRE(stored->HasValue());
		CHECK((*stored)->Codec == chunk.Encoded.Codec);
		CHECK((*stored)->Size == chunk.Bytes.Size());
		CHECK(SameBytes((*stored)->Bytes.ToByteView(), chunk.Encoded.Bytes.ToByteView()));

		Result<Optional<ByteBuffer>> decoded = store.GetDecoded(chunk.Hash);
		REQUIRE(decoded.has_value());
		REQUIRE(decoded->HasValue());
		CHECK(SameBytes((*decoded)->ToByteView(), chunk.Bytes.ToByteView()));
	}

	const ContentHash absent = HashContent(MakeRandomBytes(10, 99).ToByteView());
	CHECK(*store.Has(absent) == false);
	CHECK(IsMissing(store.Get(absent)));
	CHECK(IsMissing(store.GetDecoded(absent)));

	Array<ContentHash> asked;
	asked.PushBack(absent);

	for (const TestChunk& chunk : chunks)
	{
		asked.PushBack(chunk.Hash);
	}

	const ContentHash other_absent = HashContent(MakeRandomBytes(10, 98).ToByteView());
	asked.PushBack(other_absent);

	Array<ContentHash> missing;
	REQUIRE(store.FindMissing(asked, missing).has_value());
	REQUIRE(missing.Size() == 2);
	CHECK(missing[0] == absent);
	CHECK(missing[1] == other_absent);
}

TEST_CASE("ChunkStore: Put refuses a chunk whose hash, size or bytes are wrong and stores nothing")
{
	const TempPath folder("StoreRefuse", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();
	const ContentHash wrong_hash = HashContent(MakeRandomBytes(10, 77).ToByteView());

	for (const TestChunk& chunk : chunks)
	{
		CAPTURE(chunk.Bytes.Size());
		const ConstByteView encoded = chunk.Encoded.Bytes.ToByteView();
		const uint32 size = static_cast<uint32>(chunk.Bytes.Size());

		CHECK_FALSE(store.Put(wrong_hash, chunk.Encoded.Codec, encoded, size).has_value());
		CHECK_FALSE(store.Put(chunk.Hash, chunk.Encoded.Codec, encoded, size + 1).has_value());

		if (size != 0)
		{
			CHECK_FALSE(store.Put(chunk.Hash, chunk.Encoded.Codec, encoded, size - 1).has_value());

			ByteBuffer damaged(encoded);
			damaged.Data()[damaged.Size() / 2] ^= std::byte{0x5A};
			CHECK_FALSE(store.Put(chunk.Hash, chunk.Encoded.Codec, damaged.ToByteView(), size).has_value());
			CHECK_FALSE(store.Put(chunk.Hash, chunk.Encoded.Codec, encoded.First(encoded.Size() - 1), size).has_value());

			const EChunkCodec other_codec =
				chunk.Encoded.Codec == EChunkCodec::None ? EChunkCodec::Zstd : EChunkCodec::None;
			CHECK_FALSE(store.Put(chunk.Hash, other_codec, encoded, size).has_value());
		}

		CHECK_FALSE(store.Put(chunk.Hash, static_cast<EChunkCodec>(7), encoded, size).has_value());
		CHECK(*store.Has(chunk.Hash) == false);
	}

	CHECK_FALSE(store.Put(wrong_hash, EChunkCodec::None, {}, ChunkStore::kMaxChunkSize + 1).has_value());
	CHECK(CountChunks(store) == 0);
	CHECK(ListChunkFiles(store).IsEmpty());
}

TEST_CASE("ChunkStore: putting a chunk it already has writes nothing")
{
	const TempPath folder("StoreDoublePut", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();

	for (const TestChunk& chunk : chunks)
	{
		REQUIRE(*PutTestChunk(store, chunk));
	}

	const TestChunk& loose = chunks[6];
	const String loose_path = store.GetLoosePath(loose.Hash);
	const Result<int64> write_time = GetWriteTime(loose_path.View());
	REQUIRE(write_time.has_value());
	REQUIRE(SetWriteTime(loose_path.View(), *write_time - 1000000).has_value());

	for (const TestChunk& chunk : chunks)
	{
		CAPTURE(chunk.Bytes.Size());
		CHECK(*PutTestChunk(store, chunk) == false);
	}

	CHECK(*GetWriteTime(loose_path.View()) == *write_time - 1000000);

	const TestChunk& compressed = chunks[5];
	CHECK(
		*store.Put(
			compressed.Hash,
			EChunkCodec::None,
			compressed.Bytes.ToByteView(),
			static_cast<uint32>(compressed.Bytes.Size())) == false);
	CHECK((*store.Get(compressed.Hash))->Codec == EChunkCodec::Zstd);
	CHECK(CountChunks(store) == chunks.Size());
	CHECK(ListChunkFiles(store).Size() == 3);
}

TEST_CASE("ChunkStore: many threads put and get at once, the same chunks included")
{
	const TempPath folder("StoreThreads", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View(), 4).has_value());

	Array<TestChunk> chunks;

	for (uint64 index = 0; index < 48; ++index)
	{
		const size_t size = index % 3 == 0 ? 200 * kKiB + index : 1000 + index * 37;
		chunks.PushBack(MakeTestChunk(MakeRandomBytes(size, 1000 + index)));
	}

	constexpr uint32 kNumThreads = 8;
	std::atomic<uint32> num_failures = 0;
	std::atomic<uint32> num_written[48] = {};
	Array<std::thread> threads;

	for (uint32 thread_index = 0; thread_index < kNumThreads; ++thread_index)
	{
		threads.EmplaceBack([&, thread_index]() {
			for (size_t step = 0; step < chunks.Size(); ++step)
			{
				const size_t index = (step + thread_index * 5) % chunks.Size();
				const TestChunk& chunk = chunks[index];
				const Result<bool> written = PutTestChunk(store, chunk);

				if (!written.has_value())
				{
					++num_failures;

					continue;
				}

				num_written[index] += *written ? 1 : 0;

				const Result<Optional<ByteBuffer>> decoded = store.GetDecoded(chunk.Hash);

				if (!decoded.has_value() || !decoded->HasValue() || !SameBytes((*decoded)->ToByteView(), chunk.Bytes.ToByteView()))
				{
					++num_failures;
				}

				const size_t other = (index + chunks.Size() / 2) % chunks.Size();
				const Result<bool> has_other = store.Has(chunks[other].Hash);

				if (!has_other.has_value())
				{
					++num_failures;
				}
				else if (*has_other)
				{
					const Result<Optional<ByteBuffer>> other_bytes = store.GetDecoded(chunks[other].Hash);

					if (!other_bytes.has_value() || !other_bytes->HasValue() || !SameBytes((*other_bytes)->ToByteView(), chunks[other].Bytes.ToByteView()))
					{
						++num_failures;
					}
				}
			}
		});
	}

	for (std::thread& thread : threads)
	{
		thread.join();
	}

	CHECK(num_failures.load() == 0);

	for (size_t index = 0; index < chunks.Size(); ++index)
	{
		CAPTURE(index);

		if (IsStoredLoose(chunks[index]))
		{
			CHECK(num_written[index].load() >= 1);
		}
		else
		{
			CHECK(num_written[index].load() == 1);
		}
	}

	CHECK(CountChunks(store) == chunks.Size());
	CHECK(ListChunkFiles(store).Size() == 16);
}

TEST_CASE("ChunkStore: Remove takes a chunk out from either place")
{
	const TempPath folder("StoreRemove", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();

	for (const TestChunk& chunk : chunks)
	{
		REQUIRE(*PutTestChunk(store, chunk));
	}

	for (size_t index = 0; index < chunks.Size(); index += 2)
	{
		CAPTURE(index);
		CHECK(*store.Remove(chunks[index].Hash) == true);
		CHECK(*store.Remove(chunks[index].Hash) == false);
		CHECK(*store.Has(chunks[index].Hash) == false);
		CHECK(IsMissing(store.Get(chunks[index].Hash)));
	}

	for (size_t index = 1; index < chunks.Size(); index += 2)
	{
		CHECK(*store.Has(chunks[index].Hash));
	}

	CHECK(CountChunks(store) == chunks.Size() / 2);
	REQUIRE(*PutTestChunk(store, chunks[0]));
	CHECK(*store.Has(chunks[0].Hash));
}

TEST_CASE("ChunkStore: enumerating sees every chunk once with its stored size and place, and nothing else")
{
	const TempPath folder("StoreEnumerate", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	HashMap<ContentHash, const TestChunk*> expected;
	Array<TestChunk> chunks;

	for (uint64 index = 0; index < 40; ++index)
	{
		const size_t size = index % 4 == 0 ? 100 * kKiB + index : 10 + index * 101;
		chunks.PushBack(MakeTestChunk(MakeRandomBytes(size, 2000 + index)));
	}

	for (const TestChunk& chunk : chunks)
	{
		REQUIRE(*PutTestChunk(store, chunk));
		expected.Insert(chunk.Hash, &chunk);
	}

	const String loose_path = store.GetLoosePath(chunks[0].Hash);
	REQUIRE(WriteFileFlushed(Format("{}.leftover.tmp", loose_path).View(), MakeRandomBytes(10, 3).ToByteView()).has_value());
	REQUIRE(CreateFolders(Format("{}/00", store.GetFolder()).View()).has_value());
	REQUIRE(WriteFileFlushed(Format("{}/00/stray", store.GetFolder()).View(), MakeRandomBytes(10, 3).ToByteView()).has_value());

	HashSet<ContentHash> seen;
	size_t num_loose = 0;

	Result<> walked = store.ForEachChunk([&](const StoredChunkInfo& info) -> Result<> {
		CHECK(seen.Insert(info.Hash));
		const auto found = expected.Find(info.Hash);
		REQUIRE(found != expected.end());
		const TestChunk& chunk = *found->Value;
		CHECK(info.StoredSize == chunk.Encoded.Bytes.Size());
		CHECK((info.Location == EChunkLocation::Loose) == IsStoredLoose(chunk));
		num_loose += info.Location == EChunkLocation::Loose ? 1 : 0;

		return {};
	});

	REQUIRE(walked.has_value());
	CHECK(seen.Size() == chunks.Size());
	CHECK(num_loose == 10);

	size_t num_calls = 0;
	Result<> stopped = store.ForEachChunk([&](const StoredChunkInfo&) -> Result<> {
		++num_calls;

		return Error("Stop");
	});

	CHECK_FALSE(stopped.has_value());
	CHECK(num_calls == 1);
}

TEST_CASE("ChunkStore: enumerating and verifying page through many small chunks, and the callback may remove them")
{
	const TempPath folder("StorePages", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View(), 1).has_value());

	constexpr size_t kNumChunks = 700;

	for (uint64 index = 0; index < kNumChunks; ++index)
	{
		REQUIRE(*PutTestChunk(store, MakeTestChunk(MakeRandomBytes(64, 3000 + index))));
	}

	CHECK(CountChunks(store) == kNumChunks);

	Result<ChunkStoreVerifyStats> verified = store.Verify([](const StoredChunkInfo&, const Error&) {});
	REQUIRE(verified.has_value());
	CHECK(verified->NumChunks == kNumChunks);
	CHECK(verified->NumBad == 0);
	CHECK(verified->StoredBytes == kNumChunks * 64);

	size_t num_removed = 0;

	Result<> removed = store.ForEachChunk([&](const StoredChunkInfo& chunk) -> Result<> {
		CR_TRY_ASSIGN(const bool was_there, store.Remove(chunk.Hash));
		num_removed += was_there ? 1 : 0;

		return {};
	});

	CHECK(removed.has_value());
	CHECK(num_removed == kNumChunks);
	CHECK(CountChunks(store) == 0);
}

TEST_CASE("ChunkStore: Verify reports every damaged chunk and carries on past each")
{
	const TempPath folder("StoreVerify", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();

	for (const TestChunk& chunk : chunks)
	{
		REQUIRE(*PutTestChunk(store, chunk));
	}

	Result<ChunkStoreVerifyStats> clean = store.Verify([](const StoredChunkInfo&, const Error&) { FAIL("bad chunk"); });
	REQUIRE(clean.has_value());
	CHECK(clean->NumChunks == chunks.Size());
	CHECK(clean->NumBad == 0);

	const TestChunk& flipped_file = chunks[6];
	const String flipped_path = store.GetLoosePath(flipped_file.Hash);
	Result<ByteBuffer> file_bytes = ReadFileBytes(flipped_path.View());
	REQUIRE(file_bytes.has_value());
	file_bytes->Data()[LooseChunkHeader::kSize + 1000] ^= std::byte{1};
	REQUIRE(WriteFileFlushed(flipped_path.View(), file_bytes->ToByteView()).has_value());

	const TestChunk& truncated_file = chunks[4];
	const String truncated_path = store.GetLoosePath(truncated_file.Hash);
	Result<ByteBuffer> truncated_bytes = ReadFileBytes(truncated_path.View());
	REQUIRE(truncated_bytes.has_value());
	REQUIRE(WriteFileFlushed(truncated_path.View(), truncated_bytes->ToByteView().First(5000)).has_value());

	const TestChunk& damaged_row = chunks[2];

	{
		Result<Database> database = Database::Open(Format("{}/{}", store.GetFolder(), ChunkStore::kSmallDatabaseName).View());
		REQUIRE(database.has_value());
		Result<Statement> update = database->Prepare("UPDATE SmallChunks SET Bytes = ?1 WHERE Hash = ?2");
		REQUIRE(update.has_value());
		ByteBuffer row_bytes(damaged_row.Encoded.Bytes.ToByteView());
		row_bytes.Data()[7] ^= std::byte{0x80};
		REQUIRE(update->BindAll(row_bytes.ToByteView(), ConstByteView(reinterpret_cast<const std::byte*>(damaged_row.Hash.Bytes), ContentHash::kSize)).has_value());
		REQUIRE(update->Run().has_value());
		CHECK(database->GetNumChanges() == 1);
	}

	HashSet<ContentHash> bad;

	Result<ChunkStoreVerifyStats> checked = store.Verify([&](const StoredChunkInfo& chunk, const Error& error) {
		CHECK_FALSE(error.Message().IsEmpty());
		CHECK(bad.Insert(chunk.Hash));
	});

	REQUIRE(checked.has_value());
	CHECK(checked->NumChunks == chunks.Size());
	CHECK(checked->NumBad == 3);
	CHECK(bad.Size() == 3);
	CHECK(bad.Contains(flipped_file.Hash));
	CHECK(bad.Contains(truncated_file.Hash));
	CHECK(bad.Contains(damaged_row.Hash));
	CHECK_FALSE(store.GetDecoded(flipped_file.Hash).has_value());
	CHECK_FALSE(store.GetDecoded(damaged_row.Hash).has_value());
	CHECK_FALSE(store.Get(truncated_file.Hash).has_value());
}

TEST_CASE("ChunkStore: Get refuses a chunk whose stored size or codec no chunk can have")
{
	const TempPath folder("StoreDamagedFields", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();

	for (const TestChunk& chunk : chunks)
	{
		REQUIRE(*PutTestChunk(store, chunk));
	}

	const TestChunk& small = chunks[2];
	const TestChunk& loose = chunks[6];

	{
		Result<Database> database = Database::Open(Format("{}/{}", store.GetFolder(), ChunkStore::kSmallDatabaseName).View());
		REQUIRE(database.has_value());
		Result<Statement> update = database->Prepare("UPDATE SmallChunks SET Size = ?1, Codec = 1 WHERE Hash = ?2");
		REQUIRE(update.has_value());
		REQUIRE(update->BindAll(uint64(0xFFFFFFFF), ConstByteView(reinterpret_cast<const std::byte*>(small.Hash.Bytes), ContentHash::kSize)).has_value());
		REQUIRE(update->Run().has_value());
		CHECK(database->GetNumChanges() == 1);
	}

	const String loose_path = store.GetLoosePath(loose.Hash);
	Result<ByteBuffer> file_bytes = ReadFileBytes(loose_path.View());
	REQUIRE(file_bytes.has_value());
	file_bytes->Data()[5] = std::byte{9};
	REQUIRE(WriteFileFlushed(loose_path.View(), file_bytes->ToByteView()).has_value());

	CHECK_FALSE(store.Get(small.Hash).has_value());
	CHECK_FALSE(store.GetDecoded(small.Hash).has_value());
	CHECK_FALSE(store.Get(loose.Hash).has_value());
	CHECK(store.Get(chunks[0].Hash).has_value());
}

TEST_CASE("ChunkStore: Sync flushes small chunks, and stale temporary files are removed once old enough")
{
	const TempPath folder("StoreSync", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();

	for (const TestChunk& chunk : chunks)
	{
		REQUIRE(*PutTestChunk(store, chunk));
	}

	CHECK(store.Sync().has_value());

	const String loose_path = store.GetLoosePath(chunks[6].Hash);
	const String temporary_path = Format("{}.left{}", loose_path, ChunkStore::kTemporarySuffix);
	REQUIRE(WriteFileFlushed(temporary_path.View(), chunks[0].Bytes.ToByteView()).has_value());

	Result<uint64> kept = store.RemoveStaleTemporaryFiles();
	REQUIRE(kept.has_value());
	CHECK(*kept == 0);
	CHECK(FileExists(temporary_path.View()));

	Result<uint64> removed = store.RemoveStaleTemporaryFiles(0);
	REQUIRE(removed.has_value());
	CHECK(*removed == 1);
	CHECK_FALSE(FileExists(temporary_path.View()));
	CHECK(CountChunks(store) == chunks.Size());
	CHECK(store.Verify([](const StoredChunkInfo&, const Error&) {})->NumBad == 0);
}

TEST_CASE("ChunkStore: a reopened store still holds every chunk")
{
	const TempPath folder("StoreReopen", true);
	const Array<TestChunk> chunks = MakeMixedChunks();

	{
		ChunkStore store;
		REQUIRE(store.Open(folder.Path().View()).has_value());

		for (const TestChunk& chunk : chunks)
		{
			REQUIRE(*PutTestChunk(store, chunk));
		}

		store.Close();
		CHECK_FALSE(store.IsOpen());
	}

	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	for (const TestChunk& chunk : chunks)
	{
		CAPTURE(chunk.Bytes.Size());
		CHECK(*store.Has(chunk.Hash));
		Result<Optional<ByteBuffer>> decoded = store.GetDecoded(chunk.Hash);
		REQUIRE(decoded.has_value());
		REQUIRE(decoded->HasValue());
		CHECK(SameBytes((*decoded)->ToByteView(), chunk.Bytes.ToByteView()));
	}

	CHECK(CountChunks(store) == chunks.Size());
	CHECK(store.Verify([](const StoredChunkInfo&, const Error&) {})->NumBad == 0);
}

TEST_CASE("ChunkStore: PutMany stores chunks on both sides of the limit and says which it wrote")
{
	const TempPath folder("StorePutMany", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();
	Array<ChunkToPut> puts;

	for (const TestChunk& chunk : chunks)
	{
		puts.PushBack(MakeChunkToPut(chunk));
	}

	puts.PushBack(MakeChunkToPut(chunks[1]));
	puts.PushBack(MakeChunkToPut(chunks[6]));

	Array<bool> written;
	REQUIRE(store.PutMany(puts, written).has_value());
	REQUIRE(written.Size() == puts.Size());

	for (size_t index = 0; index < chunks.Size(); ++index)
	{
		CAPTURE(index);
		CHECK(written[index]);

		Result<Optional<ByteBuffer>> decoded = store.GetDecoded(chunks[index].Hash);
		REQUIRE(decoded.has_value());
		REQUIRE(decoded->HasValue());
		CHECK(SameBytes((*decoded)->ToByteView(), chunks[index].Bytes.ToByteView()));
		CHECK(FileExists(store.GetLoosePath(chunks[index].Hash).View()) == IsStoredLoose(chunks[index]));
	}

	CHECK_FALSE(written[chunks.Size()]);
	CHECK_FALSE(written[chunks.Size() + 1]);
	CHECK(CountChunks(store) == chunks.Size());

	REQUIRE(store.PutMany(puts, written).has_value());

	for (const bool chunk_written : written)
	{
		CHECK_FALSE(chunk_written);
	}

	REQUIRE(store.PutMany({}, written).has_value());
	CHECK(written.IsEmpty());
}

TEST_CASE("ChunkStore: PutMany checks every chunk first and stores nothing when one is refused")
{
	const TempPath folder("StorePutManyRefuse", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();
	Array<ChunkToPut> puts;

	for (const TestChunk& chunk : chunks)
	{
		puts.PushBack(MakeChunkToPut(chunk));
	}

	puts[3].Size += 1;

	Array<bool> written;
	CHECK_FALSE(store.PutMany(puts, written).has_value());
	CHECK(CountChunks(store) == 0);
	CHECK(ListChunkFiles(store).IsEmpty());

	puts[3].Size -= 1;
	puts[5].Hash.Bytes[0] ^= 1;
	CHECK_FALSE(store.PutMany(puts, written).has_value());
	CHECK(CountChunks(store) == 0);
}

TEST_CASE("ChunkStore: stale temporary files go when enumerated, verified or swept, and fresh ones stay")
{
	const TempPath folder("StoreStaleSweep", true);
	ChunkStore store;
	REQUIRE(store.Open(folder.Path().View()).has_value());

	const Array<TestChunk> chunks = MakeMixedChunks();

	for (const TestChunk& chunk : chunks)
	{
		REQUIRE(*PutTestChunk(store, chunk));
	}

	const String loose_path = store.GetLoosePath(chunks[6].Hash);
	const String stale_path = Format("{}.stale{}", loose_path, ChunkStore::kTemporarySuffix);
	const String fresh_path = Format("{}.fresh{}", loose_path, ChunkStore::kTemporarySuffix);
	const auto write_temporary = [&](const String& path, bool stale) {
		REQUIRE(WriteFileFlushed(path.View(), chunks[1].Bytes.ToByteView()).has_value());

		if (stale)
		{
			const Result<int64> write_time = GetWriteTime(path.View());
			REQUIRE(write_time.has_value());
			REQUIRE(SetWriteTime(path.View(), *write_time - StaleAgeTicks()).has_value());
		}
	};

	write_temporary(stale_path, true);
	write_temporary(fresh_path, false);
	CHECK(CountChunks(store) == chunks.Size());
	CHECK_FALSE(FileExists(stale_path.View()));
	CHECK(FileExists(fresh_path.View()));

	write_temporary(stale_path, true);
	CHECK(store.Verify([](const StoredChunkInfo&, const Error&) {})->NumBad == 0);
	CHECK_FALSE(FileExists(stale_path.View()));
	CHECK(FileExists(fresh_path.View()));

	write_temporary(stale_path, true);
	const uint32 folder_index = static_cast<uint32>(chunks[6].Hash.Bytes[0]) << 8 | chunks[6].Hash.Bytes[1];
	CHECK(*store.RemoveStaleTemporaryFilesIn(folder_index + 1, 65535) == 0);
	CHECK(FileExists(stale_path.View()));
	CHECK(*store.RemoveStaleTemporaryFilesIn(folder_index, 1) == 1);
	CHECK_FALSE(FileExists(stale_path.View()));
	CHECK(FileExists(fresh_path.View()));
	CHECK(FileExists(loose_path.View()));

	write_temporary(stale_path, true);
	CHECK(*store.RemoveStaleTemporaryFilesIn(folder_index - 3, 4) == 1);
	CHECK(CountChunks(store) == chunks.Size());
}
