// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Types.hpp>

#include <type_traits>

namespace CR {

template <typename... Ts>
struct ArgTypeList
{
	static constexpr uint32 kSize = static_cast<uint32>(sizeof...(Ts));
};

namespace Internal {

template <uint32 N, typename... Ts>
struct NthArgType;

template <typename Head, typename... Tail>
struct NthArgType<0, Head, Tail...>
{
	using Type = Head;
};

template <uint32 N, typename Head, typename... Tail>
struct NthArgType<N, Head, Tail...> : NthArgType<N - 1, Tail...>
{
};

template <uint32 N, typename List>
struct NthArgTypeOfList;

template <uint32 N, typename... Ts>
struct NthArgTypeOfList<N, ArgTypeList<Ts...>>
{
	using Type = typename NthArgType<N, Ts...>::Type;
};

} // namespace Internal

template <typename T>
concept IsFunctor = std::is_class_v<T> && requires { &T::operator(); };

template <typename T>
struct FunctionTraits;

template <typename R, typename... Args>
struct FunctionTraits<R(Args...)>
{
	using Type = R(Args...);
	using ReturnType = R;
	using ArgTypes = ArgTypeList<Args...>;
	using ThisType = void;

	static constexpr uint32 kNumArgs = static_cast<uint32>(sizeof...(Args));
	static constexpr bool kIsMemberFunction = false;
	static constexpr bool kIsNonconstMemberFunction = false;
	static constexpr bool kIsConstMemberFunction = false;
	static constexpr bool kIsFunctor = false;
	static constexpr bool kIsFunctionPointer = false;

	template <uint32 N>
	struct Arg
	{
		static_assert(N < kNumArgs, "Invalid argument index");
		using Type = typename Internal::NthArgTypeOfList<N, ArgTypes>::Type;
	};
};

template <typename R, typename... Args>
struct FunctionTraits<R (*)(Args...)> : FunctionTraits<R(Args...)>
{
	using Type = R (*)(Args...);

	static constexpr bool kIsFunctionPointer = true;
};

template <typename R, typename C, typename... Args>
struct FunctionTraits<R (C::*)(Args...)> : FunctionTraits<R(Args...)>
{
	using Type = R (C::*)(Args...);
	using ThisType = C;

	static constexpr bool kIsMemberFunction = true;
	static constexpr bool kIsNonconstMemberFunction = true;
};

template <typename R, typename C, typename... Args>
struct FunctionTraits<R (C::*)(Args...) const> : FunctionTraits<R(Args...)>
{
	using Type = R (C::*)(Args...) const;
	using ThisType = C;

	static constexpr bool kIsMemberFunction = true;
	static constexpr bool kIsConstMemberFunction = true;
};

template <typename R, typename... Args>
struct FunctionTraits<R(Args...) noexcept> : FunctionTraits<R(Args...)>
{
	using Type = R(Args...) noexcept;
};

template <typename R, typename... Args>
struct FunctionTraits<R (*)(Args...) noexcept> : FunctionTraits<R (*)(Args...)>
{
	using Type = R (*)(Args...) noexcept;
};

template <typename R, typename C, typename... Args>
struct FunctionTraits<R (C::*)(Args...) noexcept> : FunctionTraits<R (C::*)(Args...)>
{
	using Type = R (C::*)(Args...) noexcept;
};

template <typename R, typename C, typename... Args>
struct FunctionTraits<R (C::*)(Args...) const noexcept> : FunctionTraits<R (C::*)(Args...) const>
{
	using Type = R (C::*)(Args...) const noexcept;
};

template <typename T>
	requires(IsFunctor<T> && !std::is_const_v<T>)
struct FunctionTraits<T> : FunctionTraits<decltype(&T::operator())>
{
	using Type = T;

	static constexpr bool kIsFunctor = true;
};

template <typename T>
struct FunctionTraits<T&> : FunctionTraits<T>
{
	using Type = T&;
};

template <typename T>
struct FunctionTraits<T&&> : FunctionTraits<T>
{
};

template <typename T>
	requires(!std::is_function_v<T>)
struct FunctionTraits<T*> : FunctionTraits<T>
{
	using Type = T*;
};

template <typename T>
struct FunctionTraits<const T> : FunctionTraits<T>
{
	using Type = const T;
};

} // namespace CR
