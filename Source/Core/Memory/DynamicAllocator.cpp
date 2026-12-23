// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Memory/DynamicAllocator.hpp>

#include <algorithm>
#include <cstdlib>

#if CR_PLATFORM_WINDOWS
#	include <malloc.h>
#endif

namespace CR {

#if CR_BUILD_DEBUG || CR_BUILD_DEVELOPMENT
namespace {

thread_local uint64 tDynamicAllocationCount = 0;

} // namespace

uint64 GetThreadDynamicAllocationCount()
{
	return tDynamicAllocationCount;
}
#endif

void* DynamicAllocator::Allocate(size_t size, size_t alignment)
{
	CR_ASSERT(IsPowerOfTwo(alignment), "Alignment must be a power of two");

#if CR_BUILD_DEBUG || CR_BUILD_DEVELOPMENT
	++tDynamicAllocationCount;
#endif

	const size_t request_size = size == 0 ? 1 : size;

#if CR_PLATFORM_WINDOWS
	return _aligned_malloc(request_size, alignment);
#else
	const size_t request_alignment = std::max(alignment, sizeof(void*));
	void* pointer = nullptr;

	if (posix_memalign(&pointer, request_alignment, request_size) != 0)
	{
		return nullptr;
	}

	return pointer;
#endif
}

void DynamicAllocator::Free(void* pointer)
{
	if (pointer == nullptr)
	{
		return;
	}

#if CR_PLATFORM_WINDOWS
	_aligned_free(pointer);
#else
	std::free(pointer);
#endif
}

} // namespace CR
