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
#include <Crumb/Common/Protocol/ErrorCode.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>

namespace CR {

inline constexpr size_t kMaxErrorPaths = 256;

struct ErrorMessage
{
	static constexpr EMessageType kType = EMessageType::Error;

	EErrorCode Code = EErrorCode::Internal;
	String Message;
	Array<String> Paths;

	void Write(ByteWriter& writer) const;

	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR
