// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Result.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

inline constexpr size_t kMaxStreamRootSize = 2 + kMaxPathSegmentSize + 1 + kMaxPathSegmentSize;
inline constexpr size_t kMaxLocalPathSize = 4096;
inline constexpr size_t kMaxViewLineSize = kMaxDepotPathSize + 1;

void WriteWire(ByteWriter& writer, const UUID& id);
void WriteWire(ByteWriter& writer, const ContentHash& hash);
void WriteWire(ByteWriter& writer, const DepotPath& path);
void WriteWire(ByteWriter& writer, const FileType& type);

Result<> ReadWire(MemoryByteReader& reader, UUID& out_id, StringView field);
Result<> ReadWire(MemoryByteReader& reader, ContentHash& out_hash, StringView field);
Result<> ReadWire(MemoryByteReader& reader, DepotPath& out_path, StringView field);
Result<> ReadWire(MemoryByteReader& reader, FileType& out_type, StringView field);

Result<> ReadWireStreamPath(MemoryByteReader& reader, String& out_path, StringView field);
Result<> ReadWireOptionalStreamPath(MemoryByteReader& reader, String& out_path, StringView field);
Result<> ReadWireStreamRoot(MemoryByteReader& reader, String& out_root, StringView field);
Result<> ReadWireOptionalStreamRoot(MemoryByteReader& reader, String& out_root, StringView field);
Result<> ReadWireName(MemoryByteReader& reader, String& out_name, StringView field);
Result<> ReadWireStreamPattern(MemoryByteReader& reader, String& out_pattern, StringView field);
Result<> ReadWireViewLine(MemoryByteReader& reader, String& out_line, StringView field);
Result<> ReadWireChunkCodec(MemoryByteReader& reader, EChunkCodec& out_codec, StringView field);

void WriteWireStrings(ByteWriter& writer, const Array<String>& values);

Result<> ReadWireStrings(
	MemoryByteReader& reader,
	Array<String>& out_values,
	size_t max_count,
	Result<> (*read_one)(MemoryByteReader&, String&, StringView),
	StringView field);

void WriteWireHashes(ByteWriter& writer, const Array<ContentHash>& hashes);

Result<> ReadWireHashes(MemoryByteReader& reader, Array<ContentHash>& out_hashes, size_t max_count, StringView field);

} // namespace CR
