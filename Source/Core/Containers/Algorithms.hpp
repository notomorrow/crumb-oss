// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/FunctionWrapper.hpp>
#include <Core/TypeTraits.hpp>
#include <Core/Types.hpp>

#include <algorithm>
#include <concepts>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>

namespace CR {


template <typename R>
concept IsContiguousRange = requires(R& range) {
	{ range.Data() };
	{ range.Size() } -> std::convertible_to<size_t>;
};


template <IsContiguousRange R, typename Less = std::less<>>
void Sort(R& range, Less less = {})
{
	std::sort(range.Data(), range.Data() + range.Size(), less);
}


template <IsContiguousRange R, typename Less = std::less<>>
void StableSort(R& range, Less less = {})
{
	std::stable_sort(range.Data(), range.Data() + range.Size(), less);
}


template <IsContiguousRange R, typename T, typename Less = std::less<>>
size_t LowerBound(const R& range, const T& value, Less less = {})
{
	return static_cast<size_t>(std::lower_bound(range.Data(), range.Data() + range.Size(), value, less) - range.Data());
}


template <IsContiguousRange R, typename T, typename Less = std::less<>>
size_t UpperBound(const R& range, const T& value, Less less = {})
{
	return static_cast<size_t>(std::upper_bound(range.Data(), range.Data() + range.Size(), value, less) - range.Data());
}


template <IsContiguousRange R, typename T, typename Less = std::less<>>
size_t BinarySearch(const R& range, const T& value, Less less = {})
{
	const size_t index = LowerBound(range, value, less);

	if (index == range.Size() || less(value, range.Data()[index]))
	{
		return kInvalidIndex;
	}

	return index;
}


template <IsContiguousRange R, typename T>
constexpr size_t IndexOf(const R& range, const T& value)
{
	for (size_t index = 0; index < range.Size(); ++index)
	{
		if (range.Data()[index] == value)
		{
			return index;
		}
	}

	return kInvalidIndex;
}


template <IsContiguousRange R, typename T>
constexpr bool Contains(const R& range, const T& value)
{
	return CR::IndexOf(range, value) != kInvalidIndex;
}



template <IsContiguousRange R, typename Predicate>
size_t FindIndexIf(const R& range, Predicate&& predicate)
{
	const FunctionWrapper<NormalizedType<Predicate>> function{std::forward<Predicate>(predicate)};

	for (size_t index = 0; index < range.Size(); ++index)
	{
		if (function(range.Data()[index]))
		{
			return index;
		}
	}

	return kInvalidIndex;
}


template <IsContiguousRange R, typename Key>
auto* FindByName(R& range, const Key& name)
{
	auto* data = range.Data();

	for (size_t index = 0; index < range.Size(); ++index)
	{
		if (data[index].Name == name)
		{
			return data + index;
		}
	}

	return static_cast<decltype(data)>(nullptr);
}


template <IsContiguousRange R>
void Reverse(R& range)
{
	std::reverse(range.Data(), range.Data() + range.Size());
}



template <typename Iterator, typename Predicate>
Iterator FindIf(Iterator begin, Iterator end, Predicate&& predicate)
{
	const FunctionWrapper<NormalizedType<Predicate>> function{std::forward<Predicate>(predicate)};

	for (Iterator it = begin; it != end; ++it)
	{
		if (function(*it))
		{
			return it;
		}
	}

	return end;
}



template <typename Container, typename Predicate>
auto FindIf(Container& container, Predicate&& predicate)
{
	return CR::FindIf(std::begin(container), std::end(container), std::forward<Predicate>(predicate));
}


template <typename Container, typename Predicate>
bool AnyOf(const Container& container, Predicate&& predicate)
{
	const FunctionWrapper<NormalizedType<Predicate>> function{std::forward<Predicate>(predicate)};

	for (const auto& element : container)
	{
		if (function(element))
		{
			return true;
		}
	}

	return false;
}



template <typename Container, typename Predicate>
bool Every(const Container& container, Predicate&& predicate)
{
	const FunctionWrapper<NormalizedType<Predicate>> function{std::forward<Predicate>(predicate)};

	for (const auto& element : container)
	{
		if (!function(element))
		{
			return false;
		}
	}

	return true;
}



template <typename Container, typename Function>
auto Sum(const Container& container, Function&& function)
{
	const FunctionWrapper<NormalizedType<Function>> wrapper{std::forward<Function>(function)};

	using Element = decltype(*std::begin(container));
	using Result = std::remove_cvref_t<decltype(wrapper(std::declval<Element>()))>;

	Result total = Result(0);

	for (const auto& element : container)
	{
		total += wrapper(element);
	}

	return total;
}

} // namespace CR
