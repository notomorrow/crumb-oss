// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#if defined(_MSC_VER)
#	include <intrin.h>
#endif

namespace CR {

void YieldThread();

void YieldThreadDepressed();

CR_FORCEINLINE void CpuPause()
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
	_mm_pause();
#elif defined(_MSC_VER) && defined(_M_ARM64)
	__yield();
#elif defined(__x86_64__) || defined(__i386__)
	__builtin_ia32_pause();
#elif defined(__aarch64__)
	asm volatile("yield" ::: "memory");
#endif
}

class SpinBackoff
{
public:
	CR_FORCEINLINE void Wait()
	{
		if (mSpins < kSpinsBeforeYield)
		{
			++mSpins;
			CpuPause();

			return;
		}

		if (mSpins < kSpinsBeforeDepress)
		{
			++mSpins;
			YieldThread();

			return;
		}

		YieldThreadDepressed();
	}

private:
	static constexpr uint32 kSpinsBeforeYield = 16;
	static constexpr uint32 kSpinsBeforeDepress = kSpinsBeforeYield + 64;

	uint32 mSpins = 0;
};

} // namespace CR
