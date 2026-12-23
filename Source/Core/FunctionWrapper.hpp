// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/FunctionTraits.hpp>
#include <Core/Macros.hpp>

#include <type_traits>
#include <utility>

namespace CR {


template <typename T>
struct MemberObjectTraits;

template <typename C, typename R>
struct MemberObjectTraits<R C::*>
{
	using TargetType = C;
	using ReturnType = R;
};


template <typename T, bool IsConst>
concept IsMemberFunctionOf = std::is_member_function_pointer_v<T> &&
                           FunctionTraits<T>::kNumArgs == 0 &&
                           FunctionTraits<T>::kIsConstMemberFunction == IsConst;





template <typename T>
struct FunctionWrapper
{
	T Func;

	constexpr FunctionWrapper() = default;
	constexpr FunctionWrapper(const FunctionWrapper& other) = default;
	constexpr FunctionWrapper(FunctionWrapper&& other) noexcept = default;
	constexpr FunctionWrapper& operator=(const FunctionWrapper& other) = default;
	constexpr FunctionWrapper& operator=(FunctionWrapper&& other) noexcept = default;

	template <typename F>
		requires(!std::is_same_v<std::remove_cvref_t<F>, FunctionWrapper>)
	constexpr FunctionWrapper(F&& func) : Func(std::forward<F>(func))
	{
	}

	template <typename... Args>
	CR_FORCEINLINE constexpr decltype(auto) operator()(Args&&... args) const
	{
		return Func(std::forward<Args>(args)...);
	}
};

template <typename T>
	requires IsMemberFunctionOf<T, false>
struct FunctionWrapper<T>
{
	using TargetType = typename FunctionTraits<T>::ThisType;
	using ReturnType = typename FunctionTraits<T>::ReturnType;

	T MemFn = nullptr;

	constexpr FunctionWrapper() = default;

	constexpr FunctionWrapper(T mem_fn) : MemFn(mem_fn)
	{
	}

	CR_FORCEINLINE constexpr std::remove_cvref_t<ReturnType> operator()(TargetType* value) const
	{
		if (value == nullptr)
		{
			return std::remove_cvref_t<ReturnType>();
		}

		return (value->*MemFn)();
	}

	CR_FORCEINLINE constexpr decltype(auto) operator()(TargetType& value) const
	{
		return (value.*MemFn)();
	}
};

template <typename T>
	requires IsMemberFunctionOf<T, true>
struct FunctionWrapper<T>
{
	using TargetType = typename FunctionTraits<T>::ThisType;
	using ReturnType = typename FunctionTraits<T>::ReturnType;

	T MemFn = nullptr;

	constexpr FunctionWrapper() = default;

	constexpr FunctionWrapper(T mem_fn) : MemFn(mem_fn)
	{
	}

	CR_FORCEINLINE constexpr std::remove_cvref_t<ReturnType> operator()(const TargetType* value) const
	{
		if (value == nullptr)
		{
			return std::remove_cvref_t<ReturnType>();
		}

		return (value->*MemFn)();
	}

	CR_FORCEINLINE constexpr decltype(auto) operator()(const TargetType& value) const
	{
		return (value.*MemFn)();
	}
};

template <typename T>
	requires std::is_member_object_pointer_v<T>
struct FunctionWrapper<T>
{
	using TargetType = typename MemberObjectTraits<T>::TargetType;
	using ReturnType = typename MemberObjectTraits<T>::ReturnType;

	T Member = nullptr;

	constexpr FunctionWrapper() = default;

	constexpr FunctionWrapper(T member) : Member(member)
	{
	}

	CR_FORCEINLINE constexpr std::remove_cvref_t<ReturnType> operator()(const TargetType* value) const
	{
		if (value == nullptr)
		{
			return std::remove_cvref_t<ReturnType>();
		}

		return value->*Member;
	}

	CR_FORCEINLINE constexpr decltype(auto) operator()(TargetType& value) const
	{
		return value.*Member;
	}

	CR_FORCEINLINE constexpr decltype(auto) operator()(const TargetType& value) const
	{
		return value.*Member;
	}
};

template <typename TargetType, typename ReturnType>
struct FunctionWrapper<ReturnType (*)(TargetType)>
{
	using Type = ReturnType (*)(TargetType);

	Type Func = nullptr;

	constexpr FunctionWrapper() = default;

	constexpr FunctionWrapper(Type func) : Func(func)
	{
	}

	CR_FORCEINLINE constexpr decltype(auto) operator()(const TargetType& value) const
	{
		return Func(value);
	}
};

template <typename TargetType, typename ReturnType>
struct FunctionWrapper<ReturnType (*)(TargetType&)>
{
	using Type = ReturnType (*)(TargetType&);

	Type Func = nullptr;

	constexpr FunctionWrapper() = default;

	constexpr FunctionWrapper(Type func) : Func(func)
	{
	}

	CR_FORCEINLINE constexpr decltype(auto) operator()(TargetType& value) const
	{
		return Func(value);
	}
};

template <typename TargetType, typename ReturnType>
struct FunctionWrapper<ReturnType (*)(const TargetType&)>
{
	using Type = ReturnType (*)(const TargetType&);

	Type Func = nullptr;

	constexpr FunctionWrapper() = default;

	constexpr FunctionWrapper(Type func) : Func(func)
	{
	}

	CR_FORCEINLINE constexpr decltype(auto) operator()(const TargetType& value) const
	{
		return Func(value);
	}
};


template <typename ValueType>
constexpr const ValueType& KeyBy_Identity(const ValueType& value)
{
	return value;
}

} // namespace CR
