// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashSet.hpp>
#include <Crumb/Common/Content/ChunkCutter.hpp>
#include <Crumb/Common/Content/Chunker.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include "ContentTestData.hpp"

#include <Shared/SameBytes.hpp>

using namespace CR;

namespace {


ChunkerSettings MakeSmallSettings()
{
	ChunkerSettings settings;
	settings.MinSize = 4 * kKiB;
	settings.AverageSize = 16 * kKiB;
	settings.MaxSize = 64 * kKiB;

	return settings;
}

ChunkedContent ChunkOrEmpty(ConstByteView bytes, const ChunkerSettings& settings = {})
{
	Result<ChunkedContent> content = ChunkBytes(bytes, settings);
	REQUIRE(content.has_value());

	return std::move(*content);
}


void CheckChunkSizes(const ChunkedContent& content, const ChunkerSettings& settings)
{
	REQUIRE_FALSE(content.Chunks.IsEmpty());
	uint64 offset = 0;

	for (size_t index = 0; index < content.Chunks.Size(); ++index)
	{
		const ContentChunk& chunk = content.Chunks[index];
		CAPTURE(index);
		CHECK(chunk.Offset == offset);
		CHECK(chunk.Size <= settings.MaxSize);

		if (index + 1 < content.Chunks.Size())
		{
			CHECK(chunk.Size >= settings.MinSize);
		}

		offset += chunk.Size;
	}

	CHECK(offset == content.Size);
}

bool SameChunks(const ChunkedContent& a, const ChunkedContent& b)
{
	if (a.Id != b.Id || a.Size != b.Size || a.Chunks.Size() != b.Chunks.Size())
	{
		return false;
	}

	for (size_t index = 0; index < a.Chunks.Size(); ++index)
	{
		if (!(a.Chunks[index] == b.Chunks[index]))
		{
			return false;
		}
	}

	return true;
}

} // namespace

TEST_CASE("The default chunker settings are valid and bad settings are refused")
{
	CHECK(ChunkerSettings{}.Validate().has_value());
	CHECK(MakeSmallSettings().Validate().has_value());

	ChunkerSettings unordered;
	unordered.MinSize = unordered.AverageSize;
	CHECK_FALSE(unordered.Validate().has_value());

	ChunkerSettings odd_average;
	odd_average.AverageSize = 1000 * kKiB;
	CHECK_FALSE(odd_average.Validate().has_value());

	ChunkerSettings huge;
	huge.MaxSize = ChunkerSettings::kMaxChunkSizeLimit + 1;
	CHECK_FALSE(huge.Validate().has_value());
}

TEST_CASE("The gear table is fixed by its seed")
{
	const GearTable table = GearTable::FromSeed(ChunkerSettings{}.GearSeed);
	const GearTable again = GearTable::FromSeed(ChunkerSettings{}.GearSeed);
	const GearTable other = GearTable::FromSeed(1);

	CHECK(table.Values[0] == again.Values[0]);
	CHECK(table.Values[255] == again.Values[255]);
	CHECK(table.Values[0] != other.Values[0]);
	CHECK(GearTable::FromSeed(0).Values[0] == 0xE220A8397B1DCDAFull);
}

TEST_CASE("Content up to the minimum chunk size is one chunk named by the content id")
{
	const ChunkerSettings settings;
	const size_t sizes[] = {0, 1, 1000, settings.MinSize};

	for (const size_t size : sizes)
	{
		CAPTURE(size);
		const ByteBuffer bytes = MakeRandomBytes(size, size + 1);
		const ChunkedContent content = ChunkOrEmpty(bytes.ToByteView());

		REQUIRE(content.Chunks.Size() == 1);
		CHECK(content.Size == size);
		CHECK(content.Chunks[0].Size == size);
		CHECK(content.Chunks[0].Hash == content.Id);
		CHECK(content.Id == HashContent(bytes.ToByteView()));
	}
}

TEST_CASE("Chunks respect the size limits and concatenate back to the content")
{
	const ChunkerSettings small = MakeSmallSettings();
	const ByteBuffer bytes = MakeRandomBytes(4 * kMiB + 123, 11);
	ByteBuffer joined;
	ContentHasher check_hasher;
	size_t num_bad_hashes = 0;

	Result<ChunkedContent> content = ChunkBytes(
		bytes.ToByteView(),
		small,
		[&](const ContentChunk& chunk, ConstByteView chunk_bytes) -> Result<> {
			CHECK(chunk.Offset == joined.Size());
			CHECK(chunk.Size == chunk_bytes.Size());

			if (HashContent(chunk_bytes) != chunk.Hash)
			{
				++num_bad_hashes;
			}

			joined.InsertRaw(chunk_bytes.Data(), chunk_bytes.Size());

			return {};
		});

	REQUIRE(content.has_value());
	CHECK(content->Chunks.Size() > 100);
	CHECK(num_bad_hashes == 0);
	CheckChunkSizes(*content, small);
	CHECK(SameBytes(joined.ToByteView(), bytes.ToByteView()));
	CHECK(content->Id == HashContent(bytes.ToByteView()));

	const ByteBuffer large_bytes = MakeRandomBytes(24 * kMiB, 12);
	CheckChunkSizes(ChunkOrEmpty(large_bytes.ToByteView()), ChunkerSettings{});
}

TEST_CASE("Content with no boundaries is cut at the maximum chunk size")
{
	const ChunkerSettings settings;
	const ByteBuffer zeroes(10 * kMiB);
	const ChunkedContent content = ChunkOrEmpty(zeroes.ToByteView());

	REQUIRE(content.Chunks.Size() == 3);
	CHECK(content.Chunks[0].Size == settings.MaxSize);
	CHECK(content.Chunks[1].Size == settings.MaxSize);
	CHECK(content.Chunks[2].Size == 2 * kMiB);
	CHECK(content.Chunks[0].Hash == content.Chunks[1].Hash);
}

TEST_CASE("Chunking is the same however the bytes arrive")
{
	const ChunkerSettings small = MakeSmallSettings();
	const ByteBuffer bytes = MakeRandomBytes(3 * kMiB + 7, 21);
	const ChunkedContent whole = ChunkOrEmpty(bytes.ToByteView(), small);
	const ChunkedContent again = ChunkOrEmpty(bytes.ToByteView(), small);

	CHECK(SameChunks(whole, again));

	const size_t piece_sizes[] = {1, 1000, 4 * kKiB, 65537, 1 * kMiB};

	for (const size_t piece_size : piece_sizes)
	{
		CAPTURE(piece_size);
		Chunker chunker(small);
		const ConstByteView view = bytes.ToByteView();
		size_t offset = 0;
		size_t step = piece_size;
		bool updated = true;

		while (offset < view.Size())
		{
			const size_t count = step < view.Size() - offset ? step : view.Size() - offset;
			updated = chunker.Update(view.Slice(offset, count)).has_value() && updated;
			offset += count;
			step = step == piece_size ? piece_size * 2 + 1 : piece_size;
		}

		CHECK(updated);
		Result<ChunkedContent> streamed = chunker.Finish();
		REQUIRE(streamed.has_value());
		CHECK(SameChunks(*streamed, whole));
	}
}

TEST_CASE("An insert near the start of a large content leaves the later chunks unchanged")
{
	const ByteBuffer original = MakeRandomBytes(64 * kMiB, 31);
	const ByteBuffer insert = MakeRandomBytes(1 * kKiB, 32);
	const size_t insert_offset = 100 * kKiB;

	ByteBuffer edited;
	edited.SetCapacity(original.Size() + insert.Size());
	edited.InsertRaw(original.Data(), insert_offset);
	edited.InsertRaw(insert.Data(), insert.Size());
	edited.InsertRaw(original.Data() + insert_offset, original.Size() - insert_offset);

	const ChunkedContent before = ChunkOrEmpty(original.ToByteView());
	const ChunkedContent after = ChunkOrEmpty(edited.ToByteView());

	HashSet<ContentHash> before_hashes;

	for (const ContentChunk& chunk : before.Chunks)
	{
		before_hashes.Insert(chunk.Hash);
	}

	size_t num_new = 0;

	for (const ContentChunk& chunk : after.Chunks)
	{
		if (!before_hashes.Contains(chunk.Hash))
		{
			++num_new;
		}
	}

	MESSAGE("64 MiB gave " << before.Chunks.Size() << " chunks, and an insert changed " << num_new);
	CHECK(before.Chunks.Size() > 30);
	CHECK(num_new >= 1);
	CHECK(num_new <= 2);
	CHECK(after.Chunks.Size() + 2 >= before.Chunks.Size());
	CHECK(after.Chunks.Size() <= before.Chunks.Size() + 2);
}
