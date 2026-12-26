// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/IO/Zstd.hpp>

#include <Core/Error.hpp>

#include <zstd.h>

namespace CR {

namespace {

constexpr size_t kMaxRetainedScratchSize = 5 * kMiB;

struct ThreadZstdCCtx
{
	ZSTD_CCtx* pContext = nullptr;
	ByteBuffer Scratch;

	~ThreadZstdCCtx()
	{
		if (pContext != nullptr)
		{
			ZSTD_freeCCtx(pContext);
		}
	}

	ZSTD_CCtx* Get()
	{
		if (pContext == nullptr)
		{
			pContext = ZSTD_createCCtx();
		}

		return pContext;
	}

	ByteView AcquireScratch(size_t bound)
	{
		if (Scratch.GetCapacity() < bound)
		{
			Scratch.SetCapacity(bound);
		}

		Scratch.SetSize(bound, false);

		return Scratch.ToByteView();
	}

	void TrimScratch()
	{
		if (Scratch.GetCapacity() > kMaxRetainedScratchSize)
		{
			Scratch.Clear();
		}
	}
};

struct ThreadZstdDCtx
{
	ZSTD_DCtx* pContext = nullptr;

	~ThreadZstdDCtx()
	{
		if (pContext != nullptr)
		{
			ZSTD_freeDCtx(pContext);
		}
	}

	ZSTD_DCtx* Get()
	{
		if (pContext == nullptr)
		{
			pContext = ZSTD_createDCtx();
		}

		return pContext;
	}
};

thread_local ThreadZstdCCtx tZstdCCtx;
thread_local ThreadZstdDCtx tZstdDCtx;

} // namespace

Result<uint64> GetZstdFrameContentSize(ConstByteView compressed)
{
	const unsigned long long size = ZSTD_getFrameContentSize(compressed.Data(), compressed.Size());

	if (size == ZSTD_CONTENTSIZE_ERROR)
	{
		return CR_MAKE_ERROR("zstd frame header is not valid");
	}

	if (size == ZSTD_CONTENTSIZE_UNKNOWN)
	{
		return CR_MAKE_ERROR("zstd frame does not record its decoded size");
	}

	return static_cast<uint64>(size);
}

Result<ByteBuffer> CompressZstd(ConstByteView bytes, int32 level)
{
	const size_t bound = ZSTD_compressBound(bytes.Size());
	const ByteView scratch = tZstdCCtx.AcquireScratch(bound);
	const size_t size =
		ZSTD_compressCCtx(tZstdCCtx.Get(), scratch.Data(), scratch.Size(), bytes.Data(), bytes.Size(), level);

	if (ZSTD_isError(size))
	{
		tZstdCCtx.TrimScratch();

		return CR_MAKE_ERROR("zstd can't compress {} bytes: {}", bytes.Size(), StringView(ZSTD_getErrorName(size)));
	}

	ByteBuffer compressed(size, scratch.Data());
	tZstdCCtx.TrimScratch();

	return compressed;
}

Result<Optional<ByteBuffer>> TryCompressZstd(ConstByteView bytes, int32 level, size_t max_output_size)
{
	const size_t bound = ZSTD_compressBound(bytes.Size());
	const ByteView scratch = tZstdCCtx.AcquireScratch(bound);
	const size_t size =
		ZSTD_compressCCtx(tZstdCCtx.Get(), scratch.Data(), scratch.Size(), bytes.Data(), bytes.Size(), level);

	if (ZSTD_isError(size))
	{
		tZstdCCtx.TrimScratch();

		return CR_MAKE_ERROR("zstd can't compress {} bytes: {}", bytes.Size(), StringView(ZSTD_getErrorName(size)));
	}

	if (size > max_output_size)
	{
		tZstdCCtx.TrimScratch();

		return Optional<ByteBuffer>();
	}

	ByteBuffer compressed(size, scratch.Data());
	tZstdCCtx.TrimScratch();

	return Optional<ByteBuffer>(std::move(compressed));
}

Result<size_t> DecompressZstd(ConstByteView compressed, ByteView out_bytes)
{
	const size_t size =
		ZSTD_decompressDCtx(tZstdDCtx.Get(), out_bytes.Data(), out_bytes.Size(), compressed.Data(), compressed.Size());

	if (ZSTD_isError(size))
	{
		return CR_MAKE_ERROR("zstd can't decompress a frame: {}", StringView(ZSTD_getErrorName(size)));
	}

	return size;
}

} // namespace CR
