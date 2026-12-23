// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Error.hpp>
#include <Core/Macros.hpp>

#include <concepts>
#include <expected>
#include <functional>
#include <type_traits>
#include <utility>

namespace CR {

template <typename T = void, typename E = Error>
class Result;

template <typename R>
concept IsResult = requires(R* result) { []<typename T, typename E>(Result<T, E>*) {
										 }(result); };

template <typename T, typename E>
class [[nodiscard]] Result : public std::expected<T, E>
{
public:
	using Base = std::expected<T, E>;

	using Base::Base;
	using Base::operator=;

	Result() = default;

	Result(const Base& other) : Base(other) {}

	Result(Base&& other) : Base(std::move(other)) {}

	template <typename U>
		requires std::derived_from<std::remove_cvref_t<U>, E> && (!std::is_convertible_v<U, T>)
	Result(U&& error) : Base(std::unexpect, std::forward<U>(error))
	{
	}

	template <typename Self, typename F>
	constexpr auto and_then(this Self&& self, F&& function)
	{
		return Wrap(std::forward<Self>(self).Base::and_then(Unwrapping(std::forward<F>(function))));
	}

	template <typename Self, typename F>
	constexpr auto or_else(this Self&& self, F&& function)
	{
		return Wrap(std::forward<Self>(self).Base::or_else(Unwrapping(std::forward<F>(function))));
	}

	template <typename Self, typename F>
	constexpr auto transform(this Self&& self, F&& function)
	{
		return Wrap(std::forward<Self>(self).Base::transform(std::forward<F>(function)));
	}

	template <typename Self, typename F>
	constexpr auto transform_error(this Self&& self, F&& function)
	{
		return Wrap(std::forward<Self>(self).Base::transform_error(std::forward<F>(function)));
	}

private:
	template <typename U, typename G>
	static constexpr Result<U, G> Wrap(std::expected<U, G>&& expected)
	{
		return Result<U, G>(std::move(expected));
	}

	template <typename R>
	static constexpr auto ToExpected(R&& result)
	{
		if constexpr (IsResult<std::remove_cvref_t<R>>)
		{
			return typename std::remove_cvref_t<R>::Base(std::forward<R>(result));
		}
		else
		{
			return std::forward<R>(result);
		}
	}

	template <typename F>
	static constexpr auto Unwrapping(F&& function)
	{
		return [&function]<typename... V>(V&&... value) {
			return ToExpected(std::invoke(std::forward<F>(function), std::forward<V>(value)...));
		};
	}
};

template <typename T, typename E>
	requires (!std::is_void_v<T>)
constexpr bool operator==(const Result<T, E>& lhs, const T& rhs)
{
	return lhs.has_value() && static_cast<bool>(*lhs == rhs);
}

} // namespace CR

#define CR_TRY(expression)                                                                        \
	do                                                                                            \
	{                                                                                             \
		auto&& cr_try_result = (expression);                                                      \
		if (!cr_try_result.has_value()) [[unlikely]]                                              \
		{                                                                                         \
			return std::unexpected(std::forward<decltype(cr_try_result)>(cr_try_result).error()); \
		}                                                                                         \
	} while (false)

#define CR_TRY_ASSIGN(variable, expression)                                                                            \
	auto&& CR_CONCAT(cr_try_result_, __LINE__) = (expression);                                                         \
	if (!CR_CONCAT(cr_try_result_, __LINE__).has_value()) [[unlikely]]                                                 \
	{                                                                                                                  \
		return std::unexpected(                                                                                        \
			std::forward<decltype(CR_CONCAT(cr_try_result_, __LINE__))>(CR_CONCAT(cr_try_result_, __LINE__)).error()); \
	}                                                                                                                  \
	variable = *std::forward<decltype(CR_CONCAT(cr_try_result_, __LINE__))>(CR_CONCAT(cr_try_result_, __LINE__))
