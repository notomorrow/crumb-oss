// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Content/ChunkFile.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Memory/PageMemory.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Common/Content/ChunkCutter.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr size_t kMinMappedWindowSize = 4 * kMiB;

class WindowBuffer
{
public:
	explicit WindowBuffer(size_t size)
	{
		if (size < kMinMappedWindowSize)
		{
			mHeapBytes = ByteBuffer(size, false);
			mpData = mHeapBytes.Data();

			return;
		}

		const size_t page_size = GetPageSize();
		mMappedSize = (size + page_size - 1) / page_size * page_size;
		mpData = static_cast<std::byte*>(AllocatePages(mMappedSize));
	}

	WindowBuffer(const WindowBuffer&) = delete;
	WindowBuffer& operator=(const WindowBuffer&) = delete;

	~WindowBuffer()
	{
		if (mMappedSize != 0 && mpData != nullptr)
		{
			FreePages(mpData, mMappedSize);
		}
	}

	CR_FORCEINLINE std::byte* Data() const
	{
		return mpData;
	}

private:
	ByteBuffer mHeapBytes;
	std::byte* mpData = nullptr;
	size_t mMappedSize = 0;
};

class WindowHasher
{
public:
	explicit WindowHasher(TaskSystem* tasks) : mpTasks(tasks != nullptr && tasks->IsRunning() ? tasks : nullptr) {}

	void HashContent(ContentHasher& hasher, ConstByteView bytes)
	{
		if (mpTasks == nullptr)
		{
			hasher.Update(bytes);

			return;
		}

		mContentBatch.AddTask([&hasher, bytes]() { hasher.Update(bytes); });
		mpTasks->EnqueueBatch(&mContentBatch);
	}

	void HashChunks(ConstByteView window, uint64 window_offset, Span<ContentChunk> chunks)
	{
		if (mpTasks == nullptr || chunks.Size() < 2)
		{
			for (ContentChunk& chunk : chunks)
			{
				HashChunk(window, window_offset, chunk);
			}

			return;
		}

		const uint32 workers = mpTasks->GetPool(TaskThreadPoolName::Generic).NumThreads();
		const size_t batch_count = std::min<size_t>(chunks.Size(), std::max<uint32>(workers * 2, 2u));
		const size_t per_batch = chunks.Size() / batch_count;
		const size_t remainder = chunks.Size() % batch_count;
		size_t begin = 0;

		for (size_t batch = 0; batch < batch_count; ++batch)
		{
			const size_t end = begin + per_batch + (batch < remainder ? 1 : 0);

			mChunkBatch.AddTask([window, window_offset, chunks, begin, end]() {
				for (size_t index = begin; index < end; ++index)
				{
					HashChunk(window, window_offset, chunks[index]);
				}
			});

			begin = end;
		}

		mpTasks->EnqueueBatch(&mChunkBatch);
	}

	Result<> Await()
	{
		mChunkBatch.AwaitCompletion();
		mContentBatch.AwaitCompletion();

		if (mChunkBatch.HasCancelledTask() || mContentBatch.HasCancelledTask())
		{
			return Error("The task system stopped while a file was being chunked");
		}

		return {};
	}

private:
	static void HashChunk(ConstByteView window, uint64 window_offset, ContentChunk& chunk)
	{
		chunk.Hash = CR::HashContent(window.Slice(static_cast<size_t>(chunk.Offset - window_offset), chunk.Size));
	}

	TaskSystem* mpTasks = nullptr;
	TaskBatch mContentBatch;
	TaskBatch mChunkBatch;
};

ContentChunk MakeWindowChunk(uint64 window_offset, size_t begin, size_t end)
{
	ContentChunk chunk;
	chunk.Offset = window_offset + begin;
	chunk.Size = static_cast<uint32>(end - begin);

	return chunk;
}

Result<> DeliverChunks(
	ConstByteView window,
	uint64 window_offset,
	Span<const ContentChunk> chunks,
	ChunkCallback on_chunk)
{
	if (!on_chunk)
	{
		return {};
	}

	for (const ContentChunk& chunk : chunks)
	{
		CR_TRY(on_chunk(chunk, window.Slice(static_cast<size_t>(chunk.Offset - window_offset), chunk.Size)));
	}

	return {};
}

Result<> ReadWindow(File& file, StringView path, ByteView out_bytes)
{
	size_t filled = 0;

	while (filled < out_bytes.Size())
	{
		CR_TRY_ASSIGN(const uint64 count, file.ReadRaw(out_bytes.Data() + filled, out_bytes.Size() - filled));

		if (count == 0)
		{
			return CR_MAKE_ERROR("The file {} got shorter while it was being chunked", path);
		}

		filled += static_cast<size_t>(count);
	}

	return {};
}

} // namespace

Result<ChunkedContent> ChunkFile(
	StringView path,
	const ChunkerSettings& settings,
	TaskSystem* tasks,
	ChunkCallback on_chunk)
{
	CR_TRY(settings.Validate());

	File file;
	CR_TRY(file.Open(path, File::EModType::Read, File::EDataType::Binary));
	CR_TRY_ASSIGN(const uint64 file_size, file.GetFileSize());

	if (file_size == 0)
	{
		return ChunkBytes({}, settings, on_chunk);
	}

	if (file_size <= settings.MinSize)
	{
		ByteBuffer bytes(static_cast<size_t>(file_size), false);
		CR_TRY(ReadWindow(file, path, bytes.ToByteView()));

		ContentChunk chunk;
		chunk.Hash = HashContent(bytes.ToByteView());
		chunk.Offset = 0;
		chunk.Size = static_cast<uint32>(file_size);

		if (on_chunk)
		{
			CR_TRY(on_chunk(chunk, bytes.ToByteView()));
		}

		ChunkedContent content;
		content.Id = chunk.Hash;
		content.Size = file_size;
		content.Chunks.PushBack(chunk);

		return content;
	}

	ChunkedContent content;
	content.Size = file_size;

	const uint64 window_size = std::max<uint64>(kChunkFileWindowSize, uint64(settings.MaxSize) * 2);
	const size_t buffer_size = static_cast<size_t>(std::min(window_size, file_size));
	WindowBuffer buffer(buffer_size);

	if (buffer.Data() == nullptr)
	{
		return CR_MAKE_ERROR("No memory for the {} byte window to chunk {}", buffer_size, path);
	}

	ChunkCutter cutter(settings);
	ContentHasher content_hasher;
	Array<ContentChunk> window_chunks;
	uint64 chunk_start = 0;
	uint64 scanned = 0;
	bool has_single_chunk_id = false;
	ContentHash single_chunk_id;
	const bool parallel = tasks != nullptr && tasks->IsRunning();

	while (chunk_start < content.Size)
	{
		const uint64 view_size = std::min(window_size, content.Size - chunk_start);
		const bool reaches_end = chunk_start + view_size == content.Size;

		const size_t carried = static_cast<size_t>(scanned - chunk_start);
		CR_TRY(ReadWindow(file, path, ByteView(buffer.Data() + carried, static_cast<size_t>(view_size) - carried)));

		const ConstByteView window(buffer.Data(), static_cast<size_t>(view_size));
		WindowHasher hasher(tasks);

		if (parallel)
		{
			hasher.HashContent(content_hasher, window.Slice(carried));
		}

		window_chunks.Clear();
		size_t position = carried;
		size_t window_chunk_start = 0;

		while (position < window.Size())
		{
			const Optional<size_t> cut = cutter.FindCut(window.Slice(position));

			if (!cut)
			{
				break;
			}

			position += *cut;
			window_chunks.PushBack(MakeWindowChunk(chunk_start, window_chunk_start, position));
			window_chunk_start = position;
		}

		if (reaches_end && window_chunk_start < window.Size())
		{
			window_chunks.PushBack(MakeWindowChunk(chunk_start, window_chunk_start, window.Size()));
			window_chunk_start = window.Size();
		}

		if (!parallel && chunk_start == 0 && reaches_end && window_chunks.Size() == 1)
		{
			window_chunks[0].Hash = HashContent(window);
			single_chunk_id = window_chunks[0].Hash;
			has_single_chunk_id = true;
		}
		else
		{
			if (!parallel)
			{
				content_hasher.Update(window.Slice(carried));
			}

			hasher.HashChunks(window, chunk_start, window_chunks);
			CR_TRY(hasher.Await());
		}

		CR_TRY(DeliverChunks(window, chunk_start, window_chunks, on_chunk));

		for (const ContentChunk& chunk : window_chunks)
		{
			content.Chunks.PushBack(chunk);
		}

		if (window_chunk_start < window.Size())
		{
			Memory::Move(buffer.Data(), buffer.Data() + window_chunk_start, window.Size() - window_chunk_start);
		}

		scanned = chunk_start + view_size;
		chunk_start += window_chunk_start;
	}

	content.Id = has_single_chunk_id ? single_chunk_id : content_hasher.Finish();

	return content;
}

} // namespace CR
