// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Store/LooseChunkFile.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>

namespace CR {

namespace {

constexpr uint8 kMagic[4] = {'C', 'R', 'C', 'K'};

void WriteUInt32(uint8* out_bytes, uint32 value)
{
	for (size_t index = 0; index < sizeof(uint32); ++index)
	{
		out_bytes[index] = static_cast<uint8>(value >> (index * 8));
	}
}

uint32 ReadUInt32(const uint8* bytes)
{
	uint32 value = 0;

	for (size_t index = 0; index < sizeof(uint32); ++index)
	{
		value |= static_cast<uint32>(bytes[index]) << (index * 8);
	}

	return value;
}

} // namespace

void LooseChunkHeader::Write(uint8 (&out_bytes)[kSize]) const
{
	for (size_t index = 0; index < sizeof(kMagic); ++index)
	{
		out_bytes[index] = kMagic[index];
	}

	out_bytes[4] = kFormatVersion;
	out_bytes[5] = static_cast<uint8>(Codec);
	out_bytes[6] = 0;
	out_bytes[7] = 0;
	WriteUInt32(out_bytes + 8, Size);
	WriteUInt32(out_bytes + 12, EncodedSize);
}

Result<LooseChunkHeader> LooseChunkHeader::Read(const uint8 (&bytes)[kSize])
{
	for (size_t index = 0; index < sizeof(kMagic); ++index)
	{
		if (bytes[index] != kMagic[index])
		{
			return CR_MAKE_ERROR("A loose chunk file has no chunk header");
		}
	}

	if (bytes[4] != kFormatVersion)
	{
		return CR_MAKE_ERROR("A loose chunk file has format version {}, not {}", bytes[4], kFormatVersion);
	}

	if (bytes[6] != 0 || bytes[7] != 0)
	{
		return CR_MAKE_ERROR("A loose chunk file has reserved header bytes set");
	}

	LooseChunkHeader header;
	header.Codec = static_cast<EChunkCodec>(bytes[5]);
	header.Size = ReadUInt32(bytes + 8);
	header.EncodedSize = ReadUInt32(bytes + 12);

	return header;
}

Result<> WriteLooseChunkFile(StringView path, EChunkCodec codec, uint32 size, ConstByteView encoded)
{
	LooseChunkHeader header;
	header.Codec = codec;
	header.Size = size;
	header.EncodedSize = static_cast<uint32>(encoded.Size());

	uint8 header_bytes[LooseChunkHeader::kSize];
	header.Write(header_bytes);

	return WriteFileFlushed(path, ConstByteView(reinterpret_cast<const std::byte*>(header_bytes), sizeof(header_bytes)), encoded);
}

Result<LooseChunkContents> ReadLooseChunkFile(StringView path, uint32 max_encoded_size)
{
	uint8 header_bytes[LooseChunkHeader::kSize];
	LooseChunkContents contents;
	CR_TRY(ReadFileHeaderAndBody(path, header_bytes, sizeof(header_bytes), contents.Payload, uint64(max_encoded_size) + 1));
	CR_TRY_ASSIGN(contents.Header, LooseChunkHeader::Read(header_bytes));

	if (contents.Payload.Size() != contents.Header.EncodedSize)
	{
		return CR_MAKE_ERROR(
			"The loose chunk file {} holds {} payload bytes where its header gives {}",
			path,
			contents.Payload.Size(),
			contents.Header.EncodedSize);
	}

	return contents;
}

Result<Optional<LooseChunkContents>> TryReadLooseChunkFile(StringView path, uint32 max_encoded_size)
{
	Result<LooseChunkContents> read = ReadLooseChunkFile(path, max_encoded_size);

	if (read.has_value())
	{
		return Optional<LooseChunkContents>(std::move(*read));
	}

	if (!FileExists(path))
	{
		return Optional<LooseChunkContents>();
	}

	return std::unexpected(std::move(read).error());
}

} // namespace CR
