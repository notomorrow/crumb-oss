// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/IO/Zstd.hpp>

#include <Core/Error.hpp>

#include <zstd.h>

namespace CR {

namespace {

struct ThreadZstdCCtx
{
	ZSTD_CCtx* pContext = nullptr;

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
	ByteBuffer compressed(ZSTD_compressBound(bytes.Size()), false);
	const size_t size =
		ZSTD_compressCCtx(tZstdCCtx.Get(), compressed.Data(), compressed.Size(), bytes.Data(), bytes.Size(), level);

	if (ZSTD_isError(size))
	{
		return CR_MAKE_ERROR("zstd can't compress {} bytes: {}", bytes.Size(), StringView(ZSTD_getErrorName(size)));
	}

	compressed.SetSize(size, false);

	return compressed;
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
