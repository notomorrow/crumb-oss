// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/DetectFileType.hpp>

#include <Core/Bits.hpp>
#include <Core/IO/File.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Utf8.hpp>
#include <Crumb/Common/Text/TextContent.hpp>

#include <algorithm>
#include <cstring>

namespace CR {

namespace {

constexpr size_t kDetectWindowSize = 1 * kMiB;
constexpr size_t kMaxCarry = 3;

size_t GetCutSequenceSize(const uint8* bytes, size_t size)
{
	size_t start = size;

	while (start > 0 && size - start < kMaxCarry && (bytes[start - 1] & 0xC0) == 0x80)
	{
		--start;
	}

	if (start == 0)
	{
		return 0;
	}

	const uint8 lead = bytes[start - 1];
	const size_t length = (lead & 0xE0) == 0xC0 ? 2 : ((lead & 0xF0) == 0xE0 ? 3 : ((lead & 0xF8) == 0xF0 ? 4 : 1));
	const size_t available = size - (start - 1);

	return length > available ? available : 0;
}

} // namespace

Result<EFileTypeBase> DetectFileTypeBase(StringView path)
{
	File file;
	CR_TRY(file.Open(path, File::EModType::Read, File::EDataType::Binary));
	CR_TRY_ASSIGN(const uint64 file_size, file.GetFileSize());
	ByteBuffer buffer(static_cast<size_t>(std::min<uint64>(kDetectWindowSize, file_size + 1)) + kMaxCarry, false);
	uint8* bytes = reinterpret_cast<uint8*>(buffer.Data());
	size_t carried = 0;
	uint64 offset = 0;

	for (;;)
	{
		CR_TRY_ASSIGN(const uint64 count, file.ReadRaw(bytes + carried, buffer.Size() - carried));

		if (count == 0)
		{
			const StringView rest(reinterpret_cast<const char*>(bytes), carried);

			return IsValidUtf8(rest) ? EFileTypeBase::Text : EFileTypeBase::Binary;
		}

		if (offset < kTextNullScanSize)
		{
			const size_t scan = static_cast<size_t>(std::min<uint64>(count, kTextNullScanSize - offset));

			if (std::memchr(bytes + carried, 0, scan) != nullptr)
			{
				return EFileTypeBase::Binary;
			}
		}

		offset += count;
		const size_t size = carried + static_cast<size_t>(count);
		const size_t cut = GetCutSequenceSize(bytes, size);

		if (!IsValidUtf8(StringView(reinterpret_cast<const char*>(bytes), size - cut)))
		{
			return EFileTypeBase::Binary;
		}

		Memory::Move(bytes, bytes + size - cut, cut);
		carried = cut;
	}
}

} // namespace CR
