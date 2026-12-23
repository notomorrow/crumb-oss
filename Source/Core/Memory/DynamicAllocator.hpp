// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Memory/Allocator.hpp>

namespace CR {

struct DynamicAllocator
{
	template <typename T>
	using Allocation = DynamicAllocation<T>;

	void* Allocate(size_t size, size_t alignment);
	void Free(void* pointer);
};

#if CR_BUILD_DEBUG || CR_BUILD_DEVELOPMENT

uint64 GetThreadDynamicAllocationCount();
#endif

} // namespace CR
