// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Types.hpp>

#include <type_traits>

namespace CR {



template <typename T>
inline constexpr bool kHasNoPadding = std::has_unique_object_representations_v<T> ||
                                       std::is_same_v<T, float32> ||
                                       std::is_same_v<T, float64>;

template <typename T, size_t N>
inline constexpr bool kHasNoPadding<T[N]> = kHasNoPadding<T>;




template <typename T>
inline constexpr size_t kStreamedSize = sizeof(T);


template <typename T>
concept HasNoPadding = std::is_trivially_copyable_v<T> && kHasNoPadding<std::remove_cv_t<T>>;



template <typename T>
inline constexpr bool kIsCopyable = std::is_copy_constructible_v<T>;


template <typename T>
concept IsCopyable = kIsCopyable<T>;


template <typename T>
concept IsComplete = requires { sizeof(T); };



template <typename T>
using NormalizedType = std::conditional_t<
	std::is_function_v<std::remove_reference_t<T>>,
	std::add_pointer_t<std::remove_reference_t<T>>,
	std::remove_cv_t<std::remove_reference_t<T>>>;

} // namespace CR
