// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/SameBytes.hpp>
#include <Shared/TempPath.hpp>

using namespace CR;

namespace {


struct TestChunk
{
	ByteBuffer Bytes;
	ContentHash Hash;
};

TestChunk MakeChunk(uint8 value, size_t size = 1000)
{
	TestChunk chunk;
	chunk.Bytes = ByteBuffer(size, false);
	chunk.Bytes.Fill(size, 0, std::byte{value});
	chunk.Hash = HashContent(chunk.Bytes.ToByteView());

	return chunk;
}

} // namespace

TEST_CASE("ChunkCache: evicts the least recently used past its cap, and the order survives a reopen")
{
	const TempPath folder("ChunkCacheLru", true);
	const String cache_folder = folder.Sub("Cache");
	const TestChunk a = MakeChunk(1);
	const TestChunk b = MakeChunk(2);
	const TestChunk c = MakeChunk(3);
	const TestChunk d = MakeChunk(4);
	const TestChunk e = MakeChunk(5);

	{
		ChunkCache cache;
		REQUIRE(cache.Open(cache_folder.View(), 3000).has_value());
		REQUIRE(cache.Put(a.Hash, a.Bytes.ToByteView()).has_value());
		REQUIRE(cache.Put(b.Hash, b.Bytes.ToByteView()).has_value());
		REQUIRE(cache.Put(c.Hash, c.Bytes.ToByteView()).has_value());
		CHECK(cache.GetTotalSize() == 3000);
		CHECK(cache.GetCount() == 3);
		CHECK(FileExists(cache.GetChunkPath(a.Hash).View()));

		Result<Optional<ByteBuffer>> got = cache.Get(a.Hash);
		REQUIRE(got.has_value());
		REQUIRE(got->HasValue());
		CHECK(SameBytes((*got)->ToByteView(), a.Bytes.ToByteView()));

		REQUIRE(cache.Put(d.Hash, d.Bytes.ToByteView()).has_value());
		CHECK(cache.GetTotalSize() == 3000);
		CHECK(cache.Contains(a.Hash));
		CHECK_FALSE(cache.Contains(b.Hash));
		CHECK_FALSE(FileExists(cache.GetChunkPath(b.Hash).View()));
		CHECK(cache.Contains(c.Hash));
		CHECK(cache.Contains(d.Hash));
		CHECK_FALSE(cache.Get(b.Hash)->HasValue());

		REQUIRE(cache.Put(e.Hash, e.Bytes.ToByteView()).has_value());
		CHECK_FALSE(cache.Contains(c.Hash));
		CHECK(cache.Contains(a.Hash));

		const TestChunk huge = MakeChunk(9, 5000);
		REQUIRE(cache.Put(huge.Hash, huge.Bytes.ToByteView()).has_value());
		CHECK_FALSE(cache.Contains(huge.Hash));
		CHECK(cache.GetCount() == 3);

		REQUIRE(cache.Get(d.Hash).has_value());
	}

	REQUIRE(WriteTestFile(Format("{}/stray.tmp", cache_folder).View(), "junk"));

	ChunkCache reopened;
	REQUIRE(reopened.Open(cache_folder.View(), 2000).has_value());
	CHECK(reopened.GetCount() == 2);
	CHECK(reopened.GetTotalSize() == 2000);
	CHECK_FALSE(reopened.Contains(a.Hash));
	CHECK(reopened.Contains(d.Hash));
	CHECK(reopened.Contains(e.Hash));
	CHECK_FALSE(FileExists(Format("{}/stray.tmp", cache_folder).View()));

	REQUIRE(reopened.SetMaxSize(1000).has_value());
	CHECK(reopened.GetCount() == 1);
	CHECK(reopened.Contains(d.Hash));
}

TEST_CASE("ChunkCache: a deleted folder or a damaged file is a miss, and put recovers")
{
	const TempPath folder("ChunkCacheDeleted", true);
	const String cache_folder = folder.Sub("Cache");
	const TestChunk a = MakeChunk(1);
	const TestChunk b = MakeChunk(2);

	ChunkCache cache;
	REQUIRE(cache.Open(cache_folder.View(), 1'000'000).has_value());
	REQUIRE(cache.Put(a.Hash, a.Bytes.ToByteView()).has_value());
	REQUIRE(cache.Put(b.Hash, b.Bytes.ToByteView()).has_value());

	REQUIRE(WriteTestFile(cache.GetChunkPath(b.Hash).View(), "damaged"));
	Result<Optional<ByteBuffer>> damaged = cache.Get(b.Hash);
	REQUIRE(damaged.has_value());
	CHECK_FALSE(damaged->HasValue());
	CHECK_FALSE(cache.Contains(b.Hash));
	CHECK_FALSE(FileExists(cache.GetChunkPath(b.Hash).View()));

	REQUIRE(RemoveFolder(cache_folder.View()).has_value());
	Result<Optional<ByteBuffer>> gone = cache.Get(a.Hash);
	REQUIRE(gone.has_value());
	CHECK_FALSE(gone->HasValue());

	REQUIRE(cache.Put(a.Hash, a.Bytes.ToByteView()).has_value());
	Result<Optional<ByteBuffer>> back = cache.Get(a.Hash);
	REQUIRE(back.has_value());
	REQUIRE(back->HasValue());
	CHECK(SameBytes((*back)->ToByteView(), a.Bytes.ToByteView()));

	REQUIRE(cache.Clear().has_value());
	CHECK(cache.GetCount() == 0);
	CHECK(cache.GetTotalSize() == 0);
	CHECK(FolderExists(cache_folder.View()));
}
