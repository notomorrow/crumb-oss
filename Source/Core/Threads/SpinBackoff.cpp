// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Threads/SpinBackoff.hpp>

#if CR_PLATFORM_MACOS
#	include <mach/mach.h>
#	include <mach/thread_switch.h>
#else
#	include <thread>
#endif

namespace CR {

void YieldThread()
{
#if CR_PLATFORM_MACOS
	(void)thread_switch(MACH_PORT_NULL, SWITCH_OPTION_NONE, 0);
#else
	std::this_thread::yield();
#endif
}

void YieldThreadDepressed()
{
#if CR_PLATFORM_MACOS
	(void)thread_switch(MACH_PORT_NULL, SWITCH_OPTION_DEPRESS, 1);
#else
	std::this_thread::yield();
#endif
}

} // namespace CR
