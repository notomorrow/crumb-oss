// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/StoredFormReader.hpp>

#include <Core/Format.hpp>
#include <Core/Memory/Memory.hpp>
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
			Memory::Move(bytes + written, bytes + start, carriage_return - start);
			written += carriage_return - start;
			start = carriage_return + 1;
		}
		else
		{
			Memory::Move(bytes + written, bytes + start, carriage_return + 1 - start);
			written += carriage_return + 1 - start;
			start = carriage_return + 1;
		}
	}

	Memory::Move(bytes + written, bytes + start, size - start);

	return written + size - start;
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
