// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/WireTypes.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Depot/WorkspaceView.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>

#include <utility>

namespace CR {

namespace {

Result<> CheckStreamRoot(StringView root, StringView field)
{
	const size_t slash = root.StartsWith("//") ? root.Find('/', 2) : kInvalidIndex;

	if (slash == kInvalidIndex)
	{
		return CR_MAKE_ERROR("A message gives '{}' as {}, which isn't a stream root such as //Game/Main", root, field);
	}

	Result<> depot = ValidatePathSegment(root.Substring(2, slash - 2));
	Result<> stream = ValidatePathSegment(root.Substring(slash + 1));

	if (!depot || !stream)
	{
		return CR_MAKE_ERROR("A message gives '{}' as {}, which isn't a stream root such as //Game/Main", root, field);
	}

	return {};
}

} // namespace

void WriteWire(ByteWriter& writer, const UUID& id)
{
	writer.Write(id.Data0);
	writer.Write(id.Data1);
}

Result<> ReadWire(MemoryByteReader& reader, UUID& out_id, StringView field)
{
	uint64 data0 = 0;
	uint64 data1 = 0;
	CR_TRY(ReadWire(reader, data0, field));
	CR_TRY(ReadWire(reader, data1, field));
	out_id = UUID(data0, data1);

	return {};
}

void WriteWire(ByteWriter& writer, const ContentHash& hash)
{
	writer.Write(hash.Bytes, ContentHash::kSize);
}

Result<> ReadWire(MemoryByteReader& reader, ContentHash& out_hash, StringView field)
{
	if (!reader.Read(out_hash.Bytes, ContentHash::kSize))
	{
		return CR_MAKE_ERROR("A message is cut off where it should hold the hash {}", field);
	}

	return {};
}

void WriteWire(ByteWriter& writer, const DepotPath& path)
{
	writer.WriteString(path.View());
}

Result<> ReadWire(MemoryByteReader& reader, DepotPath& out_path, StringView field)
{
	String text;
	CR_TRY(ReadWireString(reader, text, kMaxDepotPathSize, field));
	Result<DepotPath> path = DepotPath::Parse(text.View());

	if (!path)
	{
		return CR_MAKE_ERROR("A message gives a refused path as {}: {}", field, path.error().Message());
	}

	out_path = std::move(*path);

	return {};
}

void WriteWire(ByteWriter& writer, const FileType& type)
{
	writer.Write(type.Base);
	writer.Write(type.Flags);
	writer.Write(type.KeepHead);
}

Result<> ReadWire(MemoryByteReader& reader, FileType& out_type, StringView field)
{
	FileType type;
	CR_TRY(ReadWireEnum(reader, type.Base, field));
	CR_TRY(ReadWire(reader, type.Flags, field));
	CR_TRY(ReadWire(reader, type.KeepHead, field));

	if ((type.Flags & ~kAllFileTypeFlags) != EFileTypeFlags::None)
	{
		return CR_MAKE_ERROR(
			"A message gives {} flag bits {:#x} that aren't file type flags",
			field,
			std::to_underlying(type.Flags));
	}

	if (type.KeepHead > kMaxKeepHead)
	{
		return CR_MAKE_ERROR("A message gives {} a KeepHead of {}, past the {} allowed", field, type.KeepHead, kMaxKeepHead);
	}

	out_type = type;

	return {};
}

Result<> ReadWireStreamPath(MemoryByteReader& reader, String& out_path, StringView field)
{
	CR_TRY(ReadWireString(reader, out_path, kMaxDepotPathSize, field));
	Result<> valid = ValidateStreamPath(out_path.View());

	if (!valid)
	{
		return CR_MAKE_ERROR("A message gives a refused path as {}: {}", field, valid.error().Message());
	}

	return {};
}

Result<> ReadWireOptionalStreamPath(MemoryByteReader& reader, String& out_path, StringView field)
{
	CR_TRY(ReadWireString(reader, out_path, kMaxDepotPathSize, field));

	if (out_path.IsEmpty())
	{
		return {};
	}

	Result<> valid = ValidateStreamPath(out_path.View());

	if (!valid)
	{
		return CR_MAKE_ERROR("A message gives a refused path as {}: {}", field, valid.error().Message());
	}

	return {};
}

Result<> ReadWireStreamRoot(MemoryByteReader& reader, String& out_root, StringView field)
{
	CR_TRY(ReadWireString(reader, out_root, kMaxStreamRootSize, field));

	return CheckStreamRoot(out_root.View(), field);
}

Result<> ReadWireOptionalStreamRoot(MemoryByteReader& reader, String& out_root, StringView field)
{
	CR_TRY(ReadWireString(reader, out_root, kMaxStreamRootSize, field));

	if (out_root.IsEmpty())
	{
		return {};
	}

	return CheckStreamRoot(out_root.View(), field);
}

Result<> ReadWireName(MemoryByteReader& reader, String& out_name, StringView field)
{
	CR_TRY(ReadWireString(reader, out_name, kMaxWireNameSize, field));
	Result<> valid = ValidatePathSegment(out_name.View());

	if (!valid)
	{
		return CR_MAKE_ERROR("A message gives a refused name as {}: {}", field, valid.error().Message());
	}

	return {};
}

Result<> ReadWireStreamPattern(MemoryByteReader& reader, String& out_pattern, StringView field)
{
	CR_TRY(ReadWireString(reader, out_pattern, kMaxDepotPathSize, field));

	if (out_pattern.View().StartsWith("//"))
	{
		return CR_MAKE_ERROR("A message gives a depot pattern as {}, which holds patterns below the stream", field);
	}

	Result<PathPattern> pattern = PathPattern::Parse(out_pattern.View());

	if (!pattern)
	{
		return CR_MAKE_ERROR("A message gives a refused pattern as {}: {}", field, pattern.error().Message());
	}

	return {};
}

Result<> ReadWireViewLine(MemoryByteReader& reader, String& out_line, StringView field)
{
	CR_TRY(ReadWireString(reader, out_line, kMaxViewLineSize, field));
	WorkspaceView view;
	Result<> added = view.AddLine(out_line.View());

	if (!added)
	{
		return CR_MAKE_ERROR("A message gives a refused view line as {}: {}", field, added.error().Message());
	}

	return {};
}

Result<> ReadWireChunkCodec(MemoryByteReader& reader, EChunkCodec& out_codec, StringView field)
{
	CR_TRY(ReadWire(reader, out_codec, field));

	if (out_codec != EChunkCodec::None && out_codec != EChunkCodec::Zstd)
	{
		return CR_MAKE_ERROR(
			"A message has {} for {}, which isn't a known chunk codec",
			std::to_underlying(out_codec),
			field);
	}

	return {};
}

void WriteWireStrings(ByteWriter& writer, const Array<String>& values)
{
	size_t total_size = sizeof(uint32);

	for (const String& value : values)
	{
		total_size += sizeof(uint32) + value.Size();
	}

	writer.Reserve(writer.Size() + total_size);
	writer.Write(static_cast<uint32>(values.Size()));

	for (const String& value : values)
	{
		writer.WriteString(value.View());
	}
}

Result<> ReadWireStrings(
	MemoryByteReader& reader,
	Array<String>& out_values,
	size_t max_count,
	Result<> (*read_one)(MemoryByteReader&, String&, StringView),
	StringView field)
{
	CR_TRY_ASSIGN(const uint32 count, ReadWireCount(reader, max_count, sizeof(uint32), field));
	out_values.Clear();
	out_values.Reserve(count);

	for (uint32 index = 0; index < count; ++index)
	{
		CR_TRY(read_one(reader, out_values.EmplaceBack(), field));
	}

	return {};
}

void WriteWireHashes(ByteWriter& writer, const Array<ContentHash>& hashes)
{
	writer.Reserve(writer.Size() + sizeof(uint32) + hashes.Size() * ContentHash::kSize);
	writer.Write(static_cast<uint32>(hashes.Size()));

	for (const ContentHash& hash : hashes)
	{
		WriteWire(writer, hash);
	}
}

Result<> ReadWireHashes(MemoryByteReader& reader, Array<ContentHash>& out_hashes, size_t max_count, StringView field)
{
	CR_TRY_ASSIGN(const uint32 count, ReadWireCount(reader, max_count, ContentHash::kSize, field));
	out_hashes.Clear();
	out_hashes.Reserve(count);

	for (uint32 index = 0; index < count; ++index)
	{
		CR_TRY(ReadWire(reader, out_hashes.EmplaceBack(), field));
	}

	return {};
}

} // namespace CR
