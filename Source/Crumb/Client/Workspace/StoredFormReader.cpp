// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/StoredFormReader.hpp>

#include <Core/Format.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Common/Content/ChunkCutter.hpp>
#include <Crumb/Common/Content/ChunkFile.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include <algorithm>
#include <cstring>

namespace CR {

namespace {

size_t NormalizeInPlace(std::byte* bytes, size_t size)
{
	const char* text = reinterpret_cast<const char*>(bytes);
	size_t written = 0;
	size_t start = 0;

	for (;;)
	{
		const void* found = start < size ? std::memchr(text + start, '\r', size - start) : nullptr;

		if (found == nullptr)
		{
			break;
		}

		const size_t carriage_return = static_cast<size_t>(static_cast<const char*>(found) - text);

		if (carriage_return + 1 < size && text[carriage_return + 1] == '\n')
		{
			if (written != start)
			{
				Memory::Move(bytes + written, bytes + start, carriage_return - start);
			}

			written += carriage_return - start;
			start = carriage_return + 1;
		}
		else
		{
			if (written != start)
			{
				Memory::Move(bytes + written, bytes + start, carriage_return + 1 - start);
			}

			written += carriage_return + 1 - start;
			start = carriage_return + 1;
		}
	}

	if (written != start)
	{
		Memory::Move(bytes + written, bytes + start, size - start);
	}

	return written + size - start;
}

constexpr uint64 kTextChunkWindowSize = 16 * kMiB;

Result<ChunkedContent> ChunkStoredTextParallel(
	StoredFormReader& reader,
	const ChunkerSettings& settings,
	TaskSystem& tasks,
	ChunkCallback on_chunk)
{
	const uint64 window_size = std::max<uint64>(kTextChunkWindowSize, uint64(settings.MaxSize) * 2);
	const size_t buffer_size = static_cast<size_t>(std::min<uint64>(window_size, std::max<uint64>(reader.GetFileSize(), 1)));
	ByteBuffer buffer(buffer_size, false);

	ChunkCutter cutter(settings);
	ContentHasher content_hasher;
	ChunkedContent content;
	Array<ContentChunk> window_chunks;
	ConstByteView leftover;
	uint64 chunk_start = 0;
	size_t carried = 0;
	bool eof = false;
	const uint32 workers = tasks.GetPool(TaskThreadPoolName::Generic).NumThreads();

	for (;;)
	{
		size_t filled = carried;

		while (filled < buffer_size)
		{
			if (leftover.IsEmpty())
			{
				if (eof)
				{
					break;
				}

				CR_TRY_ASSIGN(leftover, reader.Read());

				if (leftover.IsEmpty())
				{
					eof = true;
					break;
				}
			}

			const size_t take = std::min(buffer_size - filled, leftover.Size());
			Memory::Copy(buffer.Data() + filled, leftover.Data(), take);
			filled += take;
			leftover = leftover.Slice(take);
		}

		const bool reaches_end = eof && leftover.IsEmpty();

		if (filled == 0 && reaches_end)
		{
			if (content.Chunks.IsEmpty())
			{
				ContentChunk chunk;
				chunk.Hash = HashContent({});
				chunk.Offset = 0;
				chunk.Size = 0;

				if (on_chunk)
				{
					CR_TRY(on_chunk(chunk, {}));
				}

				content.Id = chunk.Hash;
				content.Size = 0;
				content.Chunks.PushBack(chunk);
			}

			return content;
		}

		const ConstByteView window(buffer.Data(), filled);
		TaskBatch content_batch;

		if (filled > carried)
		{
			const ConstByteView fresh = window.Slice(carried);
			content_batch.AddTask([&content_hasher, fresh]() { content_hasher.Update(fresh); });
			tasks.EnqueueBatch(&content_batch);
		}

		window_chunks.Clear();
		size_t position = carried;
		size_t window_chunk_start = 0;

		while (position < filled)
		{
			const Optional<size_t> cut = cutter.FindCut(window.Slice(position));

			if (!cut)
			{
				break;
			}

			position += *cut;
			ContentChunk& chunk = window_chunks.EmplaceBack();
			chunk.Offset = chunk_start + window_chunk_start;
			chunk.Size = static_cast<uint32>(position - window_chunk_start);
			window_chunk_start = position;
		}

		if (reaches_end && window_chunk_start < filled)
		{
			ContentChunk& chunk = window_chunks.EmplaceBack();
			chunk.Offset = chunk_start + window_chunk_start;
			chunk.Size = static_cast<uint32>(filled - window_chunk_start);
			window_chunk_start = filled;
		}

		TaskBatch chunk_batch;

		if (window_chunks.Size() < 2)
		{
			for (ContentChunk& chunk : window_chunks)
			{
				chunk.Hash = HashContent(window.Slice(static_cast<size_t>(chunk.Offset - chunk_start), chunk.Size));
			}
		}
		else
		{
			const size_t batch_count = std::min<size_t>(window_chunks.Size(), std::max<uint32>(workers * 2, 2u));
			const size_t per_batch = window_chunks.Size() / batch_count;
			const size_t remainder = window_chunks.Size() % batch_count;
			size_t begin = 0;

			for (size_t batch = 0; batch < batch_count; ++batch)
			{
				const size_t end = begin + per_batch + (batch < remainder ? 1 : 0);

				chunk_batch.AddTask([window, chunk_start, &window_chunks, begin, end]() {
					for (size_t index = begin; index < end; ++index)
					{
						ContentChunk& chunk = window_chunks[index];
						chunk.Hash = HashContent(window.Slice(static_cast<size_t>(chunk.Offset - chunk_start), chunk.Size));
					}
				});

				begin = end;
			}

			tasks.EnqueueBatch(&chunk_batch);
		}

		chunk_batch.AwaitCompletion();
		content_batch.AwaitCompletion();

		if (chunk_batch.HasCancelledTask() || content_batch.HasCancelledTask())
		{
			return Error("The task system stopped while a text file was being chunked");
		}

		for (const ContentChunk& chunk : window_chunks)
		{
			if (on_chunk)
			{
				CR_TRY(on_chunk(chunk, window.Slice(static_cast<size_t>(chunk.Offset - chunk_start), chunk.Size)));
			}

			content.Chunks.PushBack(chunk);
			content.Size += chunk.Size;
		}

		carried = filled - window_chunk_start;

		if (carried > 0)
		{
			Memory::Move(buffer.Data(), buffer.Data() + window_chunk_start, carried);
		}

		chunk_start += window_chunk_start;

		if (reaches_end)
		{
			break;
		}
	}

	content.Id = content_hasher.Finish();

	return content;
}

} // namespace

Result<> StoredFormReader::Open(StringView path, const FileType& type)
{
	mFile = File();
	CR_TRY(mFile.Open(path, File::EModType::Read, File::EDataType::Binary));
	CR_TRY_ASSIGN(mFileSize, mFile.GetFileSize());
	mStoredSize = 0;
	mbText = type.Base == EFileTypeBase::Text;
	mbHeldCarriageReturn = false;
	mbEnded = false;

	const size_t buffer_size = std::max<size_t>(2, static_cast<size_t>(std::min<uint64>(kWindowSize, mFileSize + 1)));

	if (mBuffer.Size() < buffer_size)
	{
		mBuffer = ByteBuffer(buffer_size, false);
	}

	return {};
}

Result<ConstByteView> StoredFormReader::Read()
{
	if (mbEnded)
	{
		return ConstByteView();
	}

	size_t carried = 0;

	if (mbHeldCarriageReturn)
	{
		mBuffer.Data()[0] = std::byte{'\r'};
		carried = 1;
		mbHeldCarriageReturn = false;
	}

	const size_t room = mBuffer.Size() - carried;
	CR_TRY_ASSIGN(const uint64 count, mFile.ReadRaw(mBuffer.Data() + carried, room));
	size_t size = carried + static_cast<size_t>(count);

	if (count == 0)
	{
		mbEnded = true;
	}

	if (mbText && size > 0)
	{
		if (!mbEnded && mBuffer.Data()[size - 1] == std::byte{'\r'})
		{
			mbHeldCarriageReturn = true;
			--size;
		}

		size = NormalizeInPlace(mBuffer.Data(), size);
	}

	if (size == 0 && !mbEnded)
	{
		return Read();
	}

	mStoredSize += size;

	return ConstByteView(mBuffer.Data(), size);
}

Result<StoredFormHash> HashStoredForm(StringView path, const FileType& type)
{
	StoredFormReader reader;
	CR_TRY(reader.Open(path, type));
	ContentHasher hasher;

	for (;;)
	{
		CR_TRY_ASSIGN(const ConstByteView bytes, reader.Read());

		if (bytes.IsEmpty())
		{
			break;
		}

		hasher.Update(bytes);
	}

	StoredFormHash hash;
	hash.Id = hasher.Finish();
	hash.Size = reader.GetStoredSize();
	hash.FileSize = reader.GetFileSize();

	return hash;
}

Result<ChunkedContent> ChunkStoredForm(
	StringView path,
	const FileType& type,
	const ChunkerSettings& settings,
	TaskSystem* tasks,
	ChunkCallback on_chunk)
{
	if (type.Base != EFileTypeBase::Text)
	{
		return ChunkFile(path, settings, tasks, on_chunk);
	}

	CR_TRY(settings.Validate());
	StoredFormReader reader;
	CR_TRY(reader.Open(path, type));

	if (tasks != nullptr && tasks->IsRunning() && reader.GetFileSize() > settings.MinSize)
	{
		return ChunkStoredTextParallel(reader, settings, *tasks, on_chunk);
	}

	Chunker chunker(settings);

	for (;;)
	{
		CR_TRY_ASSIGN(const ConstByteView bytes, reader.Read());

		if (bytes.IsEmpty())
		{
			break;
		}

		CR_TRY(chunker.Update(bytes, on_chunk));
	}

	return chunker.Finish(on_chunk);
}

} // namespace CR
