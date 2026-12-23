// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/IO/File.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/Chunker.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

class TaskSystem;

class StoredFormReader
{
public:
	static constexpr size_t kWindowSize = 1 * kMiB;

	StoredFormReader() = default;
	StoredFormReader(StoredFormReader&&) noexcept = default;
	StoredFormReader& operator=(StoredFormReader&&) noexcept = default;

	Result<> Open(StringView path, const FileType& type);

	Result<ConstByteView> Read();

	CR_FORCEINLINE uint64 GetFileSize() const
	{
		return mFileSize;
	}

	CR_FORCEINLINE uint64 GetStoredSize() const
	{
		return mStoredSize;
	}

private:
	File mFile;
	ByteBuffer mBuffer;
	uint64 mFileSize = 0;
	uint64 mStoredSize = 0;
	bool mbText = false;
	bool mbHeldCarriageReturn = false;
	bool mbEnded = false;
};

struct StoredFormHash
{
	ContentHash Id;
	uint64 Size = 0;
	uint64 FileSize = 0;
};

Result<StoredFormHash> HashStoredForm(StringView path, const FileType& type);

Result<ChunkedContent> ChunkStoredForm(
	StringView path,
	const FileType& type,
	const ChunkerSettings& settings = {},
	TaskSystem* tasks = nullptr,
	ChunkCallback on_chunk = nullptr);

} // namespace CR
