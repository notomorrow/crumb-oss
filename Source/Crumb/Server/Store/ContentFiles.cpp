// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Store/ContentFiles.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/IO/Zstd.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ChunkFile.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

#include <algorithm>

namespace CR {

namespace {

TaskSystem* UsableTasks(TaskSystem* tasks)
{
	return tasks != nullptr && tasks->IsRunning() ? tasks : nullptr;
}

constexpr uint64 kUploadGroupBytes = 1 * kMiB;

constexpr size_t kUploadGroupChunks = 1024;

constexpr uint64 kBatchBufferBytes = kContentBatchBytes + ChunkStore::kMaxChunkSize;

size_t BatchBufferSize(uint64 content_size)
{
	return static_cast<size_t>(std::min<uint64>(std::max<uint64>(content_size, 1), kBatchBufferBytes));
}

struct PendingUpload
{
	ContentHash Hash;
	uint64 Offset = 0;
	uint32 Size = 0;
	bool bWritten = false;
	uint64 StoredSize = 0;
};

struct UploadGroup
{
	size_t First = 0;
	size_t Count = 0;
	Result<> Stored;
};

struct UploadBatch
{
	ByteBuffer Buffer;
	Array<PendingUpload> Chunks;
	Array<UploadGroup> Groups;
	uint64 NumBytes = 0;
	TaskBatch Tasks;
	bool bRunning = false;
};

Result<> UploadChunks(ChunkStore& store, const ByteBuffer& buffer, Span<PendingUpload> chunks)
{
	Array<EncodedChunk> encoded;
	Array<ChunkToPut> puts;
	encoded.Reserve(chunks.Size());
	puts.Reserve(chunks.Size());

	for (PendingUpload& chunk : chunks)
	{
		CR_TRY_ASSIGN(EncodedChunk chunk_encoded, EncodeChunk(ConstByteView(buffer.Data() + chunk.Offset, chunk.Size)));
		chunk.StoredSize = chunk_encoded.Bytes.Size();
		encoded.PushBack(std::move(chunk_encoded));
	}

	for (size_t index = 0; index < chunks.Size(); ++index)
	{
		ChunkToPut& put = puts.EmplaceBack();
		put.Hash = chunks[index].Hash;
		put.Codec = encoded[index].Codec;
		put.Encoded = encoded[index].Bytes.ToByteView();
		put.Size = chunks[index].Size;
	}

	Array<bool> written;
	CR_TRY(store.PutMany(puts, written));

	for (size_t index = 0; index < chunks.Size(); ++index)
	{
		chunks[index].bWritten = written[index];
	}

	return {};
}

void UploadGroupOf(ChunkStore& store, UploadBatch& batch, UploadGroup& group)
{
	group.Stored = UploadChunks(store, batch.Buffer, Span<PendingUpload>(batch.Chunks.Data() + group.First, group.Count));
}

class ChunkUploader
{
public:
	ChunkUploader(ChunkStore& store, TaskSystem* tasks, StoreContentStats& stats, uint64 content_size)
		: mStore(store), mpTasks(UsableTasks(tasks)), mStats(stats), mBufferSize(BatchBufferSize(content_size))
	{
	}

	ChunkUploader(const ChunkUploader&) = delete;
	ChunkUploader& operator=(const ChunkUploader&) = delete;

	~ChunkUploader()
	{
		for (UploadBatch& batch : mBatches)
		{
			if (batch.bRunning)
			{
				batch.Tasks.AwaitCompletion();
			}
		}
	}

	Result<> Add(const ContentChunk& chunk, ConstByteView bytes)
	{
		++mStats.NumChunks;

		if (!mSeen.Insert(chunk.Hash))
		{
			return {};
		}

		UploadBatch& batch = mBatches[mFilling];

		if (batch.Buffer.IsEmpty())
		{
			batch.Buffer = ByteBuffer(mBufferSize, false);
		}

		if (batch.NumBytes + bytes.Size() > batch.Buffer.Size())
		{
			if (batch.NumBytes + bytes.Size() > kBatchBufferBytes)
			{
				return CR_MAKE_ERROR("A chunk of {} bytes is larger than the store takes", bytes.Size());
			}

			ByteBuffer grown(static_cast<size_t>(kBatchBufferBytes), false);
			Memory::Copy(grown.Data(), batch.Buffer.Data(), static_cast<size_t>(batch.NumBytes));
			batch.Buffer = std::move(grown);
		}

		Memory::Copy(batch.Buffer.Data() + batch.NumBytes, bytes.Data(), bytes.Size());
		PendingUpload& pending = batch.Chunks.EmplaceBack();
		pending.Hash = chunk.Hash;
		pending.Offset = batch.NumBytes;
		pending.Size = static_cast<uint32>(bytes.Size());
		batch.NumBytes += bytes.Size();

		if (batch.NumBytes >= kContentBatchBytes)
		{
			CR_TRY(Launch());
		}

		return {};
	}

	Result<> Finish()
	{
		CR_TRY(Launch());
		CR_TRY(Collect(mBatches[0]));

		return Collect(mBatches[1]);
	}

private:
	Result<> DropPresent(UploadBatch& batch)
	{
		Array<ContentHash> hashes;
		hashes.Reserve(batch.Chunks.Size());

		for (const PendingUpload& pending : batch.Chunks)
		{
			hashes.PushBack(pending.Hash);
		}

		Array<ContentHash> missing;
		CR_TRY(mStore.FindMissing(hashes, missing));

		size_t kept = 0;

		for (size_t index = 0; index < batch.Chunks.Size() && kept < missing.Size(); ++index)
		{
			if (batch.Chunks[index].Hash == missing[kept])
			{
				if (index != kept)
				{
					batch.Chunks[kept] = std::move(batch.Chunks[index]);
				}

				++kept;
			}
		}

		batch.Chunks.Resize(kept);

		return {};
	}

	static void MakeGroups(UploadBatch& batch)
	{
		batch.Groups.Clear();
		uint64 group_bytes = 0;

		for (size_t index = 0; index < batch.Chunks.Size(); ++index)
		{
			if (batch.Groups.IsEmpty() || group_bytes >= kUploadGroupBytes || batch.Groups.Back().Count >= kUploadGroupChunks)
			{
				UploadGroup& group = batch.Groups.EmplaceBack();
				group.First = index;
				group_bytes = 0;
			}

			++batch.Groups.Back().Count;
			group_bytes += batch.Chunks[index].Size;
		}
	}

	Result<> Launch()
	{
		UploadBatch& batch = mBatches[mFilling];
		mFilling ^= 1;
		CR_TRY(Collect(mBatches[mFilling]));

		if (batch.Chunks.IsEmpty())
		{
			return {};
		}

		CR_TRY(DropPresent(batch));
		MakeGroups(batch);

		if (mpTasks == nullptr)
		{
			for (UploadGroup& group : batch.Groups)
			{
				UploadGroupOf(mStore, batch, group);
			}

			return {};
		}

		for (UploadGroup& group : batch.Groups)
		{
			batch.Tasks.AddTask([this, &batch, &group]() { UploadGroupOf(mStore, batch, group); });
		}

		batch.bRunning = true;
		mpTasks->EnqueueBatch(&batch.Tasks);

		return {};
	}

	Result<> Collect(UploadBatch& batch)
	{
		Result<> result;

		if (batch.bRunning)
		{
			batch.Tasks.AwaitCompletion();
			batch.bRunning = false;

			if (batch.Tasks.HasCancelledTask())
			{
				result = CR_MAKE_ERROR("The task system stopped while chunks were being stored");
			}

			batch.Tasks.ResetState();
		}

		for (const UploadGroup& group : batch.Groups)
		{
			if (result.has_value() && !group.Stored.has_value())
			{
				result = group.Stored;
			}
		}

		if (result.has_value())
		{
			for (const PendingUpload& pending : batch.Chunks)
			{
				Tally(pending);
			}
		}

		batch.Chunks.Clear();
		batch.Groups.Clear();
		batch.NumBytes = 0;

		return result;
	}

	void Tally(const PendingUpload& pending)
	{
		if (pending.bWritten)
		{
			++mStats.NumChunksWritten;
			mStats.ChunkBytesWritten += pending.Size;
			mStats.StoredBytesWritten += pending.StoredSize;
		}
	}

	ChunkStore& mStore;
	TaskSystem* mpTasks = nullptr;
	StoreContentStats& mStats;
	HashSet<ContentHash> mSeen;
	size_t mBufferSize = 0;
	UploadBatch mBatches[2];
	uint32 mFilling = 0;
};

struct PendingDownload
{
	const ContentChunk* pChunk = nullptr;
	ByteView Bytes;
	Result<> Decoded;
};

struct DownloadBatch
{
	ByteBuffer Buffer;
	Array<PendingDownload> Chunks;
	TaskBatch Tasks;
	bool bRunning = false;
};

Result<> DecodeStoredChunk(ChunkStore& store, PendingDownload& pending)
{
	const ContentChunk& chunk = *pending.pChunk;
	CR_TRY_ASSIGN(const Optional<StoredChunk> stored, store.Get(chunk.Hash));

	if (!stored.HasValue())
	{
		return CR_MAKE_ERROR("The chunk {} is not in the store", chunk.Hash);
	}

	if (stored->Size != chunk.Size)
	{
		return CR_MAKE_ERROR("The chunk {} is {} bytes in the store but {} in its content", chunk.Hash, stored->Size, chunk.Size);
	}

	const ByteView out_bytes = pending.Bytes;

	if (stored->Codec == EChunkCodec::None)
	{
		if (stored->Bytes.Size() != chunk.Size)
		{
			return CR_MAKE_ERROR("The raw chunk {} holds {} bytes where {} were expected", chunk.Hash, stored->Bytes.Size(), chunk.Size);
		}

		Memory::Copy(out_bytes.Data(), stored->Bytes.Data(), stored->Bytes.Size());
	}
	else
	{
		if (stored->Bytes.IsEmpty() || GetZstdMaxDecodedSize(stored->Bytes.Size()) < chunk.Size)
		{
			return CR_MAKE_ERROR("The zstd chunk {} of {} bytes can't decode to {} bytes", chunk.Hash, stored->Bytes.Size(), chunk.Size);
		}

		CR_TRY_ASSIGN(const size_t decoded_size, DecompressZstd(stored->Bytes.ToByteView(), out_bytes));

		if (decoded_size != chunk.Size)
		{
			return CR_MAKE_ERROR("The zstd chunk {} decoded to {} bytes where {} were expected", chunk.Hash, decoded_size, chunk.Size);
		}
	}

	if (HashContent(out_bytes) != chunk.Hash)
	{
		return CR_MAKE_ERROR("The chunk {} in the store is damaged", chunk.Hash);
	}

	return {};
}

void DownloadChunk(ChunkStore& store, PendingDownload& pending)
{
	pending.Decoded = DecodeStoredChunk(store, pending);
}

Result<> CheckChunkList(const ChunkedContent& content)
{
	if (content.Chunks.IsEmpty())
	{
		return CR_MAKE_ERROR("The content {} has no chunks", content.Id);
	}

	uint64 offset = 0;

	for (const ContentChunk& chunk : content.Chunks)
	{
		if (chunk.Offset != offset || chunk.Size > ChunkStore::kMaxChunkSize)
		{
			return CR_MAKE_ERROR("The content {} has a chunk list with a gap, an overlap or a chunk too large", content.Id);
		}

		offset += chunk.Size;
	}

	if (offset != content.Size)
	{
		return CR_MAKE_ERROR("The content {} has chunks totalling {} bytes, not {}", content.Id, offset, content.Size);
	}

	return {};
}

class ContentAssembler
{
public:
	ContentAssembler(ChunkStore& store, const ChunkedContent& content, TaskSystem* tasks, File& file)
		: mStore(store), mContent(content), mpTasks(UsableTasks(tasks)), mFile(file)
	{
	}

	ContentAssembler(const ContentAssembler&) = delete;
	ContentAssembler& operator=(const ContentAssembler&) = delete;

	~ContentAssembler()
	{
		for (DownloadBatch& batch : mBatches)
		{
			if (batch.bRunning)
			{
				batch.Tasks.AwaitCompletion();
			}
		}
	}

	Result<> Run()
	{
		uint32 current = 0;
		Fill(mBatches[current]);

		while (!mBatches[current].Chunks.IsEmpty())
		{
			const uint32 next = current ^ 1;
			Fill(mBatches[next]);
			CR_TRY(Write(mBatches[current]));
			current = next;
		}

		const ContentHash id = mHasher.Finish();

		if (id != mContent.Id)
		{
			return CR_MAKE_ERROR("The content assembled from the store hashes to {} where {} was expected", id, mContent.Id);
		}

		return {};
	}

private:
	void Fill(DownloadBatch& batch)
	{
		uint64 num_bytes = 0;

		if (batch.Buffer.IsEmpty())
		{
			batch.Buffer = ByteBuffer(BatchBufferSize(mContent.Size), false);
		}

		while (mNext < mContent.Chunks.Size() && (batch.Chunks.IsEmpty() || num_bytes < kContentBatchBytes))
		{
			const ContentChunk& chunk = mContent.Chunks[mNext++];
			PendingDownload& pending = batch.Chunks.EmplaceBack();
			pending.pChunk = &chunk;
			pending.Bytes = ByteView(batch.Buffer.Data() + num_bytes, chunk.Size);
			num_bytes += chunk.Size;
		}

		if (batch.Chunks.IsEmpty())
		{
			return;
		}

		if (mpTasks == nullptr)
		{
			for (PendingDownload& pending : batch.Chunks)
			{
				DownloadChunk(mStore, pending);
			}

			return;
		}

		for (PendingDownload& pending : batch.Chunks)
		{
			batch.Tasks.AddTask([this, &pending]() { DownloadChunk(mStore, pending); });
		}

		batch.bRunning = true;
		mpTasks->EnqueueBatch(&batch.Tasks);
	}

	Result<> Write(DownloadBatch& batch)
	{
		if (batch.bRunning)
		{
			batch.Tasks.AwaitCompletion();
			batch.bRunning = false;
			const bool cancelled = batch.Tasks.HasCancelledTask();
			batch.Tasks.ResetState();

			if (cancelled)
			{
				return CR_MAKE_ERROR("The task system stopped while a content was being read");
			}
		}

		for (PendingDownload& pending : batch.Chunks)
		{
			CR_TRY(pending.Decoded);
			mHasher.Update(pending.Bytes);
			CR_TRY(mFile.WriteRaw(pending.Bytes.Data(), pending.Bytes.Size()));
		}

		batch.Chunks.Clear();

		return {};
	}

	ChunkStore& mStore;
	const ChunkedContent& mContent;
	TaskSystem* mpTasks = nullptr;
	File& mFile;
	ContentHasher mHasher;
	DownloadBatch mBatches[2];
	size_t mNext = 0;
};

Result<> AssembleContent(ChunkStore& store, const ChunkedContent& content, StringView path, TaskSystem* tasks)
{
	File file;
	CR_TRY(file.Open(path, File::EModType::Write, File::EDataType::Binary));

	{
		ContentAssembler assembler(store, content, tasks, file);
		CR_TRY(assembler.Run());
	}

	return file.Close();
}

} // namespace

Result<ChunkedContent> StoreContent(
	ChunkStore& store,
	StringView path,
	TaskSystem* tasks,
	StoreContentStats* out_stats,
	const ChunkerSettings& settings)
{
	CR_TRY_ASSIGN(const uint64 file_size, GetFileSize(path));
	StoreContentStats stats;
	ChunkUploader uploader(store, tasks, stats, file_size);

	CR_TRY_ASSIGN(
		ChunkedContent content,
		ChunkFile(path, settings, tasks, [&uploader](const ContentChunk& chunk, ConstByteView bytes) -> Result<> {
			return uploader.Add(chunk, bytes);
		}));
	CR_TRY(uploader.Finish());

	if (out_stats != nullptr)
	{
		*out_stats = stats;
	}

	return content;
}

Result<> LoadContent(ChunkStore& store, const ChunkedContent& content, StringView path, TaskSystem* tasks)
{
	CR_TRY(CheckChunkList(content));

	const StringView folder = FolderOf(path);

	if (!folder.IsEmpty() && !FolderExists(folder))
	{
		CR_TRY(CreateFolders(folder));
	}

	const String temporary_path = Format("{}.{}.tmp", path, UUID().ToString());

	if (Result<> assembled = AssembleContent(store, content, temporary_path.View(), tasks); !assembled.has_value())
	{
		(void)RemoveFile(temporary_path.View());

		return assembled;
	}

	if (Result<> renamed = RenameFile(temporary_path.View(), path); !renamed.has_value())
	{
		(void)RemoveFile(temporary_path.View());

		return renamed;
	}

	return {};
}

} // namespace CR
