// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/StoredContentCheck.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

namespace {

struct CheckedChunk
{
	const ContentChunk* pChunk = nullptr;
	Result<Optional<ByteBuffer>> Bytes = Optional<ByteBuffer>();
};

struct CheckBatch
{
	Array<CheckedChunk> Chunks;
	TaskBatch Tasks;
	bool bRunning = false;
};

class StoredContentChecker
{
public:
	StoredContentChecker(ChunkStore& store, const ChunkedContent& content, TaskSystem* tasks, const std::atomic<bool>* stopping)
		: mStore(store), mContent(content), mpTasks(tasks != nullptr && tasks->IsRunning() ? tasks : nullptr), mpStopping(stopping)
	{
	}

	StoredContentChecker(const StoredContentChecker&) = delete;
	StoredContentChecker& operator=(const StoredContentChecker&) = delete;

	~StoredContentChecker()
	{
		for (CheckBatch& batch : mBatches)
		{
			if (batch.bRunning)
			{
				batch.Tasks.AwaitCompletion();
			}
		}
	}

	Result<EStoredContentCheck> Run()
	{
		uint32 current = 0;
		Fill(mBatches[current]);

		while (!mBatches[current].Chunks.IsEmpty())
		{
			if (mpStopping != nullptr && mpStopping->load(std::memory_order_acquire))
			{
				return CR_MAKE_ERROR("The server is stopping");
			}

			const uint32 next = current ^ 1;
			Fill(mBatches[next]);
			CR_TRY_ASSIGN(const Optional<EStoredContentCheck> verdict, Hash(mBatches[current]));

			if (verdict.HasValue())
			{
				return *verdict;
			}

			current = next;
		}

		return mHasher.Finish() == mContent.Id ? EStoredContentCheck::Matches : EStoredContentCheck::Mismatch;
	}

private:
	static void Read(ChunkStore& store, CheckedChunk& chunk)
	{
		chunk.Bytes = store.GetDecodedUnchecked(chunk.pChunk->Hash);
	}

	void Fill(CheckBatch& batch)
	{
		uint64 num_bytes = 0;

		while (mNext < mContent.Chunks.Size() && (batch.Chunks.IsEmpty() || num_bytes < kStoredContentBatchBytes))
		{
			const ContentChunk& chunk = mContent.Chunks[mNext++];
			batch.Chunks.EmplaceBack().pChunk = &chunk;
			num_bytes += chunk.Size;
		}

		if (batch.Chunks.IsEmpty())
		{
			return;
		}

		if (mpTasks == nullptr)
		{
			for (CheckedChunk& chunk : batch.Chunks)
			{
				Read(mStore, chunk);
			}

			return;
		}

		for (CheckedChunk& chunk : batch.Chunks)
		{
			batch.Tasks.AddTask([this, &chunk]() { Read(mStore, chunk); });
		}

		batch.bRunning = true;
		mpTasks->EnqueueBatch(&batch.Tasks);
	}

	Result<Optional<EStoredContentCheck>> Hash(CheckBatch& batch)
	{
		if (batch.bRunning)
		{
			batch.Tasks.AwaitCompletion();
			batch.bRunning = false;
			const bool cancelled = batch.Tasks.HasCancelledTask();
			batch.Tasks.ResetState();

			if (cancelled)
			{
				return CR_MAKE_ERROR("The task system stopped while a content was being hashed");
			}
		}

		Optional<EStoredContentCheck> verdict;

		for (CheckedChunk& chunk : batch.Chunks)
		{
			if (!chunk.Bytes.has_value())
			{
				return chunk.Bytes.error();
			}

			if (!chunk.Bytes->HasValue())
			{
				verdict = EStoredContentCheck::MissingChunk;
				break;
			}

			const ByteBuffer& bytes = **chunk.Bytes;

			if (bytes.Size() != chunk.pChunk->Size)
			{
				verdict = EStoredContentCheck::Mismatch;
				break;
			}

			mHasher.Update(bytes.ToByteView());
		}

		batch.Chunks.Clear();

		return verdict;
	}

	ChunkStore& mStore;
	const ChunkedContent& mContent;
	TaskSystem* mpTasks = nullptr;
	const std::atomic<bool>* mpStopping = nullptr;
	ContentHasher mHasher;
	CheckBatch mBatches[2];
	size_t mNext = 0;
};

} // namespace

Result<EStoredContentCheck> CheckStoredContent(
	ChunkStore& store,
	const ChunkedContent& content,
	TaskSystem* tasks,
	const std::atomic<bool>* stopping)
{
	StoredContentChecker checker(store, content, tasks, stopping);

	return checker.Run();
}

} // namespace CR
