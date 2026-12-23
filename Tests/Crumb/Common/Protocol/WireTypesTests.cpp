// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

using namespace CR;

TEST_CASE("Ids, hashes, depot paths and file types round trip through the writer and reader")
{
	const UUID id(0x0011223344556677ull, 0x8899AABBCCDDEEFFull);
	ContentHash hash;

	for (size_t index = 0; index < ContentHash::kSize; ++index)
	{
		hash.Bytes[index] = static_cast<uint8>(index * 7 + 1);
	}

	Result<DepotPath> path = DepotPath::Parse("//Game/Main/Caf\xC3\xA9/Map.level");
	REQUIRE(path.has_value());
	Result<FileType> type = FileType::Parse("Binary+Executable+KeepHead=4");
	REQUIRE(type.has_value());

	ByteWriter writer;
	WriteWire(writer, id);
	WriteWire(writer, hash);
	WriteWire(writer, *path);
	WriteWire(writer, *type);
	writer.Write(ChangeId(1204));
	writer.Write(PendingChangeId(31));
	writer.Write(FileId(~uint64(0)));

	MemoryByteReader reader(writer.View());
	UUID id_back = UUID::Invalid();
	ContentHash hash_back;
	DepotPath path_back;
	FileType type_back;
	ChangeId change = {};
	PendingChangeId pending = {};
	FileId file = {};
	REQUIRE(ReadWire(reader, id_back, "the id").has_value());
	REQUIRE(ReadWire(reader, hash_back, "the hash").has_value());
	REQUIRE(ReadWire(reader, path_back, "the path").has_value());
	REQUIRE(ReadWire(reader, type_back, "the type").has_value());
	REQUIRE(ReadWire(reader, change, "the change").has_value());
	REQUIRE(ReadWire(reader, pending, "the pending change").has_value());
	REQUIRE(ReadWire(reader, file, "the file").has_value());
	CHECK(reader.Remaining() == 0);

	CHECK(id_back == id);
	CHECK(hash_back == hash);
	CHECK(path_back == *path);
	CHECK(path_back.StreamPath() == "Caf\xC3\xA9/Map.level");
	CHECK(type_back == *type);
	CHECK(change == ChangeId(1204));
	CHECK(pending == PendingChangeId(31));
	CHECK(file == FileId(~uint64(0)));

	const std::byte* bytes = writer.View().Data();
	CHECK(bytes[0] == std::byte{0x77});
	CHECK(bytes[16] == std::byte{1});
}

TEST_CASE("Reading wire types refuses a refused path, unknown type bits and cut-off bytes")
{
	ByteWriter bad_path;
	bad_path.WriteString("//Game/Main/../x");
	MemoryByteReader path_reader(bad_path.View());
	DepotPath path;
	Result<> read_path = ReadWire(path_reader, path, "the path");
	REQUIRE_FALSE(read_path.has_value());
	CHECK(read_path.error().Message().Contains("the path"));
	CHECK(path.IsEmpty());

	ByteWriter bad_base;
	bad_base.Write(uint8(2));
	bad_base.Write(uint32(0));
	bad_base.Write(uint32(0));
	MemoryByteReader base_reader(bad_base.View());
	FileType type;
	CHECK_FALSE(ReadWire(base_reader, type, "the type").has_value());

	ByteWriter bad_flags;
	bad_flags.Write(EFileTypeBase::Text);
	bad_flags.Write(uint32(0x10));
	bad_flags.Write(uint32(0));
	MemoryByteReader flags_reader(bad_flags.View());
	CHECK_FALSE(ReadWire(flags_reader, type, "the type").has_value());

	ByteWriter bad_keep;
	bad_keep.Write(EFileTypeBase::Binary);
	bad_keep.Write(EFileTypeFlags::Exclusive);
	bad_keep.Write(uint32(kMaxKeepHead + 1));
	MemoryByteReader keep_reader(bad_keep.View());
	CHECK_FALSE(ReadWire(keep_reader, type, "the type").has_value());

	const uint8 short_bytes[31] = {};
	MemoryByteReader hash_reader(ConstByteView(reinterpret_cast<const std::byte*>(short_bytes), sizeof(short_bytes)));
	ContentHash hash;
	CHECK_FALSE(ReadWire(hash_reader, hash, "the hash").has_value());

	MemoryByteReader id_reader(ConstByteView(reinterpret_cast<const std::byte*>(short_bytes), 15));
	UUID id = UUID::Invalid();
	CHECK_FALSE(ReadWire(id_reader, id, "the id").has_value());
}
