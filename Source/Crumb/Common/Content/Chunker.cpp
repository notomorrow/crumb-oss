// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Content/Chunker.hpp>

#include <utility>

namespace CR {

Chunker::Chunker(const ChunkerSettings& settings) : mCutter(settings) {}

Result<> Chunker::Update(ConstByteView bytes, ChunkCallback on_chunk)
{
	mContentHasher.Update(bytes);

	while (bytes.Size() != 0)
	{
		const Optional<size_t> cut = mCutter.FindCut(bytes);

		if (!cut)
		{
			if (mPending.GetCapacity() < mCutter.GetSettings().MaxSize)
			{
				mPending.SetCapacity(mCutter.GetSettings().MaxSize);
			}

			mPending.InsertRaw(bytes.Data(), bytes.Size());

			break;
		}

		const ConstByteView ending = bytes.First(*cut);
		bytes = bytes.Slice(*cut);

		if (mPending.Size() == 0)
		{
			CR_TRY(EmitChunk(ending, on_chunk));
			continue;
		}

		mPending.InsertRaw(ending.Data(), ending.Size());
		CR_TRY(EmitChunk(mPending.ToByteView(), on_chunk));
		mPending.SetSize(0, false);
	}

	return {};
}

Result<ChunkedContent> Chunker::Finish(ChunkCallback on_chunk)
{
	const ContentHash content_id = mContentHasher.Finish();

	if (mPending.Size() != 0 || mContent.Chunks.IsEmpty())
	{
		if (mContent.Chunks.IsEmpty())
		{
			CR_TRY(EmitChunkWithHash(mPending.ToByteView(), content_id, on_chunk));
		}
		else
		{
			CR_TRY(EmitChunk(mPending.ToByteView(), on_chunk));
		}
	}

	ChunkedContent content = std::move(mContent);
	content.Id = content_id;

	mContent = {};
	mContentHasher.Reset();
	mPending.SetSize(0, false);
	mCutter.Reset();

	return content;
}

Result<> Chunker::EmitChunk(ConstByteView bytes, ChunkCallback on_chunk)
{
	return EmitChunkWithHash(bytes, HashContent(bytes), on_chunk);
}

Result<> Chunker::EmitChunkWithHash(ConstByteView bytes, const ContentHash& hash, ChunkCallback on_chunk)
{
	ContentChunk chunk;
	chunk.Hash = hash;
	chunk.Offset = mContent.Size;
	chunk.Size = static_cast<uint32>(bytes.Size());

	if (on_chunk)
	{
		CR_TRY(on_chunk(chunk, bytes));
	}

	mContent.Size += bytes.Size();
	mContent.Chunks.PushBack(chunk);

	return {};
}

Result<ChunkedContent> ChunkBytes(ConstByteView bytes, const ChunkerSettings& settings, ChunkCallback on_chunk)
{
	CR_TRY(settings.Validate());

	Chunker chunker(settings);
	CR_TRY(chunker.Update(bytes, on_chunk));

	return chunker.Finish(on_chunk);
}

} // namespace CR
