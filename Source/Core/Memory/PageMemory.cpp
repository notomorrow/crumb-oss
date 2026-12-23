// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Memory/PageMemory.hpp>

#if CR_PLATFORM_WINDOWS
#	include <Windows.h>
#else
#	include <sys/mman.h>
#	include <unistd.h>
#endif

namespace CR {

size_t GetPageSize()
{
#if CR_PLATFORM_WINDOWS
	static const size_t sPageSize = [] {
		SYSTEM_INFO info;
		GetSystemInfo(&info);

		return static_cast<size_t>(info.dwPageSize);
	}();
#else
	static const size_t sPageSize = static_cast<size_t>(sysconf(_SC_PAGESIZE));
#endif

	return sPageSize;
}

void* AllocatePages(size_t size)
{
#if CR_PLATFORM_WINDOWS
	return VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
	void* pointer = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	return pointer == MAP_FAILED ? nullptr : pointer;
#endif
}

void FreePages(void* pointer, size_t size)
{
	if (pointer == nullptr)
	{
		return;
	}

#if CR_PLATFORM_WINDOWS
	(void)size;
	VirtualFree(pointer, 0, MEM_RELEASE);
#else
	munmap(pointer, size);
#endif
}

bool ProtectPagesNoAccess(void* pointer, size_t size)
{
#if CR_PLATFORM_WINDOWS
	DWORD old_protection = 0;

	return VirtualProtect(pointer, size, PAGE_NOACCESS, &old_protection) != 0;
#else
	return mprotect(pointer, size, PROT_NONE) == 0;
#endif
}

} // namespace CR
