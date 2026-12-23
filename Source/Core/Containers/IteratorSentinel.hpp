// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>
#include <Core/Types.hpp>

namespace CR {

#if CR_ASSERTS

struct IteratorSentinel
{
	uint32 Version = 0;

	CR_FORCEINLINE void Invalidate()
	{
		++Version;
	}
};

#else

struct IteratorSentinel
{
	CR_FORCEINLINE void Invalidate() {}
};

#endif

} // namespace CR
