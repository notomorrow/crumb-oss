// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Result.hpp>

namespace CR {

class FrameStream
{
public:
	virtual ~FrameStream() = default;

	virtual Result<> ReadExact(ByteView out_bytes) = 0;
	virtual Result<> WriteAll(ConstByteView bytes) = 0;
};

} // namespace CR
