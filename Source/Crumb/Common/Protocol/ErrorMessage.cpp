// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/ErrorMessage.hpp>

#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

Result<> ReadErrorPath(MemoryByteReader& reader, String& out_path, StringView field)
{
	return ReadWireString(reader, out_path, kMaxDepotPathSize, field);
}

} // namespace

void ErrorMessage::Write(ByteWriter& writer) const
{
	writer.Write(Code);
	writer.WriteString(Message.View());
	WriteWireStrings(writer, Paths);
}

Result<> ErrorMessage::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Code, "the error code"));
	CR_TRY(ReadWireString(reader, Message, kMaxWireTextSize, "the error text"));
	CR_TRY(ReadWireStrings(reader, Paths, kMaxErrorPaths, ReadErrorPath, "the paths an error names"));

	if (Code == EErrorCode::None)
	{
		Code = EErrorCode::Internal;
	}

	return {};
}

} // namespace CR
