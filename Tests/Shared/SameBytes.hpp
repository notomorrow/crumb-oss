// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Memory/Memory.hpp>

#include <cstddef>

namespace CR {

inline bool SameBytes(ConstByteView a, ConstByteView b)
{
	return a.Size() == b.Size() && (a.IsEmpty() || Memory::Compare(a.Data(), b.Data(), a.Size()) == 0);
}

inline bool SameBytes(ConstByteView a, const void* b, size_t size)
{
	return SameBytes(a, ConstByteView(static_cast<const std::byte*>(b), size));
}

} // namespace CR
