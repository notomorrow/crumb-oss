// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <bit>
#include <cstddef>

namespace CR {

inline constexpr size_t kKiB = 1024;
inline constexpr size_t kMiB = 1024 * 1024;
inline constexpr size_t kGiB = 1024 * kMiB;

inline constexpr size_t kCacheLineSize = 64;

CR_FORCEINLINE constexpr bool IsPowerOfTwo(size_t value)
{
	return value != 0 && (value & (value - 1)) == 0;
}

CR_FORCEINLINE constexpr size_t AlignUp(size_t value, size_t alignment)
{
	return (value + alignment - 1) & ~(alignment - 1);
}

CR_FORCEINLINE constexpr size_t AlignDown(size_t value, size_t alignment)
{
	return value & ~(alignment - 1);
}

CR_FORCEINLINE constexpr uint32 DivideRoundUp(uint32 value, uint32 divisor)
{
	return value / divisor + static_cast<uint32>(value % divisor != 0);
}

template <typename T, size_t PaddingBytes = AlignUp(sizeof(T), kCacheLineSize) - sizeof(T)>
struct CacheLinePadded
{
	T Value;
	std::byte Padding[PaddingBytes];
};

template <typename T>
struct CacheLinePadded<T, 0>
{
	T Value;
};

CR_FORCEINLINE constexpr bool IsRangeInside(size_t offset, size_t count, size_t size)
{
	return count <= size && offset <= size - count;
}

CR_FORCEINLINE constexpr uint64 PackUint32Pair(uint32 high, uint32 low)
{
	return (static_cast<uint64>(high) << 32) | low;
}

CR_FORCEINLINE constexpr uint64 PackInt32Pair(int32 high, int32 low)
{
	return PackUint32Pair(static_cast<uint32>(high), static_cast<uint32>(low));
}

CR_FORCEINLINE constexpr uint32 GetHighUint32(uint64 packed)
{
	return static_cast<uint32>(packed >> 32);
}

CR_FORCEINLINE constexpr uint32 GetLowUint32(uint64 packed)
{
	return static_cast<uint32>(packed);
}

CR_FORCEINLINE constexpr bool IsAligned(size_t value, size_t alignment)
{
	return (value & (alignment - 1)) == 0;
}

CR_FORCEINLINE bool IsAligned(const void* pointer, size_t alignment)
{
	return IsAligned(reinterpret_cast<uintptr>(pointer), alignment);
}

CR_FORCEINLINE constexpr uint32 FloorLog2(uint64 value)
{
	return static_cast<uint32>(std::bit_width(value)) - 1;
}

constexpr uint32 BitReverse32(uint32 bits)
{
#if CR_HAS_BUILTIN(__builtin_bitreverse32)
	return __builtin_bitreverse32(bits);
#else
	bits = (bits << 16u) | (bits >> 16u);
	bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
	bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
	bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);

	return ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
#endif
}

} // namespace CR
