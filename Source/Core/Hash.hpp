// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <bit>
#include <cmath>
#include <concepts>
#include <type_traits>

namespace CR {


inline constexpr uint64 kHashSeed = 0xCBF29CE484222325ull;



CR_FORCEINLINE constexpr uint64 MixHash(uint64 value)
{
	value ^= value >> 33;
	value *= 0xFF51AFD7ED558CCDull;
	value ^= value >> 33;
	value *= 0xC4CEB9FE1A85EC53ull;
	value ^= value >> 33;

	return value;
}



CR_FORCEINLINE constexpr uint32 HashUint32(uint32 value)
{
	value ^= value >> 16;
	value *= 0x7FEB352Du;
	value ^= value >> 15;
	value *= 0x846CA68Bu;
	value ^= value >> 16;

	return value;
}


CR_FORCEINLINE constexpr float32 GetHashUnit(uint32 hash, uint32 byte)
{
	return static_cast<float32>((hash >> (byte * 8u)) & 0xFFu) / 255.0f;
}



CR_FORCEINLINE constexpr uint64 HashBytes(const char* bytes, size_t size, uint64 seed = kHashSeed)
{
	uint64 hash = seed;

	for (size_t index = 0; index < size; ++index)
	{
		hash ^= static_cast<uint8>(bytes[index]);
		hash *= 0x100000001B3ull;
	}

	return hash;
}


inline uint64 HashBytes(const void* data, size_t size, uint64 seed = kHashSeed)
{
	return HashBytes(static_cast<const char*>(data), size, seed);
}


CR_FORCEINLINE constexpr uint64 HashCombine(uint64 seed, uint64 value)
{
	return seed ^ (MixHash(value) + 0x9E3779B97F4A7C15ull + (seed << 6) + (seed >> 2));
}



template <typename T>
	requires std::is_floating_point_v<T>
CR_FORCEINLINE auto FloatKeyBits(T value)
{
	using Bits = std::conditional_t<sizeof(T) == sizeof(uint64), uint64, uint32>;

	if (value == T(0))
	{
		return Bits(0);
	}

	return std::bit_cast<Bits>(value);
}



struct ContainerKeyEqual
{
	template <typename L, typename R>
	CR_FORCEINLINE bool operator()(const L& left, const R& right) const
	{
		if constexpr (std::is_floating_point_v<L> && std::is_same_v<L, R>)
		{
			return FloatKeyBits(left) == FloatKeyBits(right);
		}
		else
		{
			return left == right;
		}
	}
};



struct ContainerKeyLess
{
	template <typename L, typename R>
	CR_FORCEINLINE bool operator()(const L& left, const R& right) const
	{
		if constexpr (std::is_floating_point_v<L> && std::is_same_v<L, R>)
		{
			if (std::isnan(right))
			{
				return !std::isnan(left) || FloatKeyBits(left) < FloatKeyBits(right);
			}

			return left < right;
		}
		else
		{
			return left < right;
		}
	}
};



template <typename T>
struct Hasher
{
};

template <typename T>
concept HasGetHashMember = requires(const T& value) {
	{ value.GetHash() } -> std::convertible_to<uint64>;
};

template <typename T>
	requires HasGetHashMember<T>
struct Hasher<T>
{
	CR_FORCEINLINE uint64 operator()(const T& value) const
	{
		return value.GetHash();
	}
};

template <typename T>
	requires std::is_integral_v<T> || std::is_enum_v<T>
struct Hasher<T>
{
	CR_FORCEINLINE uint64 operator()(T value) const
	{
		return static_cast<uint64>(value);
	}
};

template <typename T>
struct Hasher<T*>
{
	CR_FORCEINLINE uint64 operator()(const T* value) const
	{
		return static_cast<uint64>(reinterpret_cast<uintptr>(value));
	}
};

template <typename T>
	requires std::is_floating_point_v<T>
struct Hasher<T>
{
	CR_FORCEINLINE uint64 operator()(T value) const
	{
		return static_cast<uint64>(FloatKeyBits(value));
	}
};


template <typename T>
concept IsHashable = requires(const T& value) {
	{ Hasher<T>{}(value) } -> std::convertible_to<uint64>;
};




template <typename K, typename Key>
struct HashLookup
{
};

template <typename K>
struct HashLookup<K, K>
{
	CR_FORCEINLINE static const K& Convert(const K& key)
	{
		return key;
	}
};


template <typename K, typename Key>
concept HashesLike = requires(const Key& key) { HashLookup<K, std::remove_cvref_t<Key>>::Convert(key); };


template <typename K, typename Key>
	requires HashesLike<K, Key>
CR_FORCEINLINE decltype(auto) ToLookupKey(const Key& key)
{
	return HashLookup<K, std::remove_cvref_t<Key>>::Convert(key);
}


template <IsHashable T>
CR_FORCEINLINE uint64 ComputeHash(const T& value)
{
	return Hasher<T>{}(value);
}

} // namespace CR
