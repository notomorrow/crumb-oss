// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Error.hpp>
#include <Core/Function.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Database/DatabasePool.hpp>

#include <atomic>

namespace CR {

class TaskSystem;

enum class EChunkLocation : uint8
{
	Small,
	Loose,
};

struct StoredChunk
{
	EChunkCodec Codec = EChunkCodec::None;
	uint32 Size = 0;
	ByteBuffer Bytes;
};

struct ChunkToPut
{
	ContentHash Hash;
	EChunkCodec Codec = EChunkCodec::None;
	ConstByteView Encoded;
	uint32 Size = 0;
};

struct StoredChunkInfo
{
	ContentHash Hash;
	uint64 StoredSize = 0;
	EChunkLocation Location = EChunkLocation::Small;
};

struct ChunkStoreVerifyStats
{
	uint64 NumChunks = 0;
	uint64 NumBad = 0;
	uint64 StoredBytes = 0;
};

using StoredChunkCallback = FunctionRef<Result<>(const StoredChunkInfo& chunk)>;

using BadChunkCallback = FunctionRef<void(const StoredChunkInfo& chunk, const Error& error)>;

class ChunkStore
{
public:
	static constexpr uint32 kSmallChunkLimit = 64 * kKiB;

	static constexpr uint32 kMaxChunkSize = ChunkerSettings::kMaxChunkSizeLimit;

	static constexpr uint32 kStaleTemporarySeconds = 60 * 60;

	static constexpr uint32 kStaleSweepFoldersPerOpen = 16;

	static constexpr StringView kSmallDatabaseName = "Small.db";

	static constexpr StringView kTemporarySuffix = ".tmp";

	ChunkStore() = default;
	ChunkStore(const ChunkStore&) = delete;
	ChunkStore& operator=(const ChunkStore&) = delete;

	Result<> Open(StringView folder, uint32 reader_count = 8);

	void Close();

	bool IsOpen() const
	{
		return mPool.IsOpen();
	}

	StringView GetFolder() const
	{
		return mFolder.View();
	}

	Result<bool> Has(const ContentHash& hash);

	Result<> FindMissing(Span<const ContentHash> hashes, Array<ContentHash>& out_missing);

	Result<bool> Put(const ContentHash& hash, EChunkCodec codec, ConstByteView encoded, uint32 size);

	Result<> PutMany(Span<const ChunkToPut> chunks, Array<bool>& out_written, TaskSystem* tasks = nullptr);

	Result<> Sync();

	Result<Optional<StoredChunk>> Get(const ContentHash& hash);

	Result<Optional<ByteBuffer>> GetDecoded(const ContentHash& hash);

	Result<Optional<ByteBuffer>> GetDecodedUnchecked(const ContentHash& hash);

	Result<bool> Remove(const ContentHash& hash);

	Result<uint64> RemoveMany(Span<const ContentHash> hashes);

	Result<> ForEachChunk(StoredChunkCallback on_chunk);

	Result<ChunkStoreVerifyStats> Verify(
		BadChunkCallback on_bad,
		TaskSystem* tasks = nullptr,
		FunctionRef<void(const ContentHash&)> on_valid = nullptr);

	Result<uint64> RemoveStaleTemporaryFiles(uint32 min_age_seconds = kStaleTemporarySeconds);

	Result<uint64> RemoveStaleTemporaryFilesIn(
		uint32 first_folder,
		uint32 num_folders,
		uint32 min_age_seconds = kStaleTemporarySeconds);

	String GetLoosePath(const ContentHash& hash) const;

	Result<> BackupSmallDatabase(StringView destination_path);

private:
	Result<bool> HasSmall(Database& reader, const ContentHash& hash);
	Result<bool> PutSmall(const ContentHash& hash, EChunkCodec codec, ConstByteView encoded, uint32 size);
	Result<bool> PutLoose(
		const ContentHash& hash,
		EChunkCodec codec,
		ConstByteView encoded,
		uint32 size,
		bool check_small = true);

	bool IsLooseDirKnown(const ContentHash& hash) const;
	void MarkLooseDirKnown(const ContentHash& hash);
	void ClearLooseDirKnown(const ContentHash& hash);

	Result<> ForEachLooseFile(FunctionRef<Result<>(const ContentHash& hash, StringView path, uint64 file_size)> on_file);

	String mFolder;
	DatabasePool mPool;
	std::atomic<uint64> mCreatedLooseDirs[1024]{};
};

} // namespace CR
