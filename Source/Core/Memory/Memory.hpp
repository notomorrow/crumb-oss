// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Types.hpp>

#include <cstring>
#include <type_traits>

namespace CR {

namespace Memory {

inline constexpr uint8 kGarbleByte = 0xAD;
inline constexpr bool kGarbleEnabled = CR_BUILD_DEBUG || CR_BUILD_DEVELOPMENT;

template <typename T>
	requires std::is_same_v<T, void> || std::is_trivially_copyable_v<T>
T* Fill(T* dst, uint8 value, size_t size)
{
	CR_ASSERT(size == 0 || dst != nullptr, "Filling through a null pointer");

	return static_cast<T*>(std::memset(reinterpret_cast<void*>(dst), value, size));
}

template <typename T>
	requires std::is_same_v<T, void> || std::is_trivially_copyable_v<T>
T* Zero(T* dst, size_t size)
{
	return Fill(dst, uint8(0), size);
}

inline void Garble(void* dst, size_t size)
{
	if constexpr (kGarbleEnabled)
	{
		if (size != 0)
		{
			Fill(dst, kGarbleByte, size);
		}
	}
	else
	{
		(void)dst;
		(void)size;
	}
}

template <typename T>
	requires std::is_same_v<T, void> || std::is_trivially_copyable_v<T>
T* Copy(T* dst, const T* src, size_t size)
{
	CR_ASSERT(size == 0 || (dst != nullptr && src != nullptr), "Copying through a null pointer");

	return static_cast<T*>(std::memcpy(reinterpret_cast<void*>(dst), reinterpret_cast<const void*>(src), size));
}

template <typename T>
	requires std::is_same_v<T, void> || std::is_trivially_copyable_v<T>
T* Move(T* dst, const T* src, size_t size)
{
	CR_ASSERT(size == 0 || (dst != nullptr && src != nullptr), "Moving through a null pointer");

	return static_cast<T*>(std::memmove(reinterpret_cast<void*>(dst), reinterpret_cast<const void*>(src), size));
}

template <typename T>
	requires std::is_same_v<T, void> || std::is_trivially_copyable_v<T>
int Compare(const T* a, const T* b, size_t size)
{
	CR_ASSERT(size == 0 || (a != nullptr && b != nullptr), "Comparing through a null pointer");

	if (size == 0)
	{
		return 0;
	}

	return std::memcmp(reinterpret_cast<const void*>(a), reinterpret_cast<const void*>(b), size);
}

} // namespace Memory

} // namespace CR
