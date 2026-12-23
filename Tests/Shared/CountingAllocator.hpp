// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Types.hpp>

namespace CR {

struct CountingAllocator
{
	template <typename T>
	using Allocation = DynamicAllocation<T>;

	static inline uint32 sAllocations = 0;
	static inline uint32 sFrees = 0;

	static void Reset()
	{
		sAllocations = 0;
		sFrees = 0;
	}

	void* Allocate(size_t size, size_t alignment)
	{
		++sAllocations;

		return DynamicAllocator().Allocate(size, alignment);
	}

	void Free(void* pointer)
	{
		++sFrees;
		DynamicAllocator().Free(pointer);
	}
};

} // namespace CR
