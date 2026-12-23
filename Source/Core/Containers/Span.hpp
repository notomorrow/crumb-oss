// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Containers/Algorithms.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <algorithm>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace CR {

template <typename R, typename T>
concept IsContiguousRangeOf = requires(R& range) {
	{ range.Data() };
	{ range.Size() } -> std::convertible_to<size_t>;
} && std::is_convertible_v<std::remove_pointer_t<decltype(std::declval<R&>().Data())> (*)[], T (*)[]>;

template <typename T>
class Span
{
public:
	constexpr Span() = default;

	constexpr Span(T* data, size_t size) : mpData(data), mSize(size) {}

	template <typename End>
		requires std::is_same_v<End, T*>
	constexpr Span(T* first, End last) : mpData(first), mSize(static_cast<size_t>(last - first))
	{
		CR_ASSERT(first <= last, "Span range ends before it starts");
	}

	template <size_t N>
	constexpr Span(T (&elements)[N]) : mpData(elements), mSize(N)
	{
	}

	template <typename R>
		requires(!std::is_same_v<std::remove_cvref_t<R>, Span> && IsContiguousRangeOf<R, T>)
	constexpr Span(R& range) : mpData(range.Data()), mSize(static_cast<size_t>(range.Size()))
	{
	}

	template <typename U>
		requires(!std::is_same_v<U, T> && std::is_convertible_v<U (*)[], T (*)[]>)
	constexpr Span(const Span<U>& other) : mpData(other.Data()), mSize(other.Size())
	{
	}

	CR_FORCEINLINE constexpr size_t Size() const
	{
		return mSize;
	}

	CR_FORCEINLINE constexpr size_t ByteSize() const
	{
		return mSize * sizeof(T);
	}

	CR_FORCEINLINE constexpr bool IsEmpty() const
	{
		return mSize == 0;
	}

	CR_FORCEINLINE constexpr bool Any() const
	{
		return mSize != 0;
	}

	CR_FORCEINLINE constexpr T* Data() const
	{
		return mpData;
	}

	CR_FORCEINLINE constexpr T& operator[](size_t index) const
	{
		CR_ASSERT(index < mSize, "Span index out of range");
		return mpData[index];
	}

	CR_FORCEINLINE constexpr T& Front() const
	{
		return (*this)[0];
	}

	CR_FORCEINLINE constexpr T& Back() const
	{
		CR_ASSERT(mSize > 0, "Back of an empty span");
		return mpData[mSize - 1];
	}

	CR_FORCEINLINE constexpr T* begin() const
	{
		return mpData;
	}

	CR_FORCEINLINE constexpr T* end() const
	{
		return mpData + mSize;
	}

	constexpr Span Slice(size_t offset, size_t count = kInvalidIndex) const
	{
		CR_ASSERT(offset <= mSize, "Slice starts past the end");
		return Span(mpData + offset, std::min(count, mSize - offset));
	}

	constexpr Span First(size_t count) const
	{
		CR_ASSERT(count <= mSize, "Span has fewer elements than asked for");
		return Span(mpData, count);
	}

	constexpr Span Last(size_t count) const
	{
		CR_ASSERT(count <= mSize, "Span has fewer elements than asked for");
		return Span(mpData + mSize - count, count);
	}

	template <typename U>
	constexpr size_t IndexOf(const U& value) const
	{
		return CR::IndexOf(*this, value);
	}

	template <typename U>
	constexpr bool Contains(const U& value) const
	{
		return IndexOf(value) != kInvalidIndex;
	}

	template <typename U>
	constexpr bool ContentEquals(Span<U> other) const
	{
		return mSize == other.Size() && std::equal(mpData, mpData + mSize, other.Data());
	}

	auto ToByteView() const
	{
		using Byte = std::conditional_t<std::is_const_v<T>, const std::byte, std::byte>;

		return Span<Byte>(reinterpret_cast<Byte*>(mpData), ByteSize());
	}

private:
	T* mpData = nullptr;
	size_t mSize = 0;
};

template <typename T, size_t N>
Span(T (&)[N]) -> Span<T>;

template <typename R>
Span(R&) -> Span<std::remove_pointer_t<decltype(std::declval<R&>().Data())>>;

using ByteView = Span<std::byte>;

using ConstByteView = Span<const std::byte>;

template <typename P>
concept IsPointerArgument = std::is_pointer_v<std::remove_cvref_t<P>>;

template <typename P>
	requires IsPointerArgument<P>
constexpr auto ToByteView(P&& ptr)
{
	using T = std::remove_pointer_t<std::remove_cvref_t<P>>;
	using Byte = std::conditional_t<std::is_const_v<T>, const std::byte, std::byte>;

	return Span<Byte>(reinterpret_cast<Byte*>(ptr), sizeof(T));
}

template <typename T, size_t N>
constexpr auto ToByteView(T (&elements)[N])
{
	using Byte = std::conditional_t<std::is_const_v<T>, const std::byte, std::byte>;

	return Span<Byte>(reinterpret_cast<Byte*>(elements), sizeof(T) * N);
}

} // namespace CR
