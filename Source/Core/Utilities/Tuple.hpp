// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>

#include <concepts>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

namespace CR {

template <typename... Types>
class Tuple;

template <size_t... Index>
struct TupleIndices
{
};

template <typename Sequence, size_t Start>
struct MakeTupleIndices_Impl;

template <size_t... Index, size_t Start>
struct MakeTupleIndices_Impl<std::index_sequence<Index...>, Start>
{
	using Type = TupleIndices<(Start + Index)...>;
};

template <size_t End, size_t Start = 0>
struct MakeTupleIndices
{
	using Type = typename MakeTupleIndices_Impl<std::make_index_sequence<End - Start>, Start>::Type;
};

template <typename TupleType>
struct TupleSize;

template <typename... Types>
struct TupleSize<Tuple<Types...>>
{
	static constexpr size_t value = sizeof...(Types);
};

template <size_t Index, size_t Depth, typename First, typename... Rest>
struct TupleElement_SelectType_Impl
{
	using Type = typename TupleElement_SelectType_Impl<Index, Depth + 1, Rest...>::Type;
};

template <size_t Depth, typename First, typename... Rest>
struct TupleElement_SelectType_Impl<Depth, Depth, First, Rest...>
{
	using Type = First;
};

template <size_t Index, typename... Types>
struct TupleElement
{
	static_assert(Index < sizeof...(Types), "Tuple element index out of range");
	using Type = typename TupleElement_SelectType_Impl<Index, 0, Types...>::Type;
};

template <size_t Index, typename TupleType>
struct TupleElement_Tuple;

template <size_t Index, typename... Types>
struct TupleElement_Tuple<Index, Tuple<Types...>>
{
	using Type = typename TupleElement<Index, Types...>::Type;
};

template <typename T, typename TupleType>
struct FindTypeElementIndex;

template <typename T, typename... Types>
struct FindTypeElementIndex<T, Tuple<Types...>>
{
	static constexpr size_t value = []() {
		constexpr bool matches[] = {std::is_same_v<T, Types>..., false};

		for (size_t index = 0; index < sizeof...(Types); ++index)
		{
			if (matches[index])
			{
				return index;
			}
		}

		return size_t(-1);
	}();
};

template <typename T, typename TupleType>
concept IsInTuple = FindTypeElementIndex<T, TupleType>::value != size_t(-1);

template <size_t Index, typename T>
struct TupleLeaf
{
	TupleLeaf() = default;

	template <typename U>
	constexpr explicit TupleLeaf(U&& value) : Value(std::forward<U>(value))
	{
	}

	T Value;
};

template <typename Indices, typename... Types>
struct Tuple_Impl;

template <size_t... Indices, typename... Types>
struct Tuple_Impl<TupleIndices<Indices...>, Types...> : TupleLeaf<Indices, Types>...
{
	Tuple_Impl() = default;

	template <typename... Values>
	constexpr explicit Tuple_Impl(std::in_place_t, Values&&... values)
		: TupleLeaf<Indices, Types>(std::forward<Values>(values))...
	{
	}
};

template <typename... Types>
class Tuple
{
public:
	static constexpr size_t kSize = sizeof...(Types);

	using Indices = typename MakeTupleIndices<sizeof...(Types)>::Type;

	constexpr Tuple() = default;

	template <typename... Values>
		requires(
			sizeof...(Values) == sizeof...(Types) &&
			sizeof...(Types) > 0 &&
			!(sizeof...(Types) == 1 && (std::is_same_v<std::remove_cvref_t<Values>, Tuple> && ...)))
	constexpr Tuple(Values&&... values) : mImpl(std::in_place, std::forward<Values>(values)...)
	{
	}

	constexpr Tuple(const Tuple&) = default;
	constexpr Tuple(Tuple&&) = default;

	constexpr Tuple& operator=(const Tuple& other)
	{
		AssignFrom(other, Indices());
		return *this;
	}

	constexpr Tuple& operator=(Tuple&& other)
	{
		MoveFrom(std::move(other), Indices());
		return *this;
	}

	template <typename... Others>
		requires(sizeof...(Others) == sizeof...(Types))
	constexpr Tuple& operator=(const Tuple<Others...>& other)
	{
		AssignFrom(other, Indices());
		return *this;
	}

	template <typename... Others>
		requires(sizeof...(Others) == sizeof...(Types))
	constexpr Tuple& operator=(Tuple<Others...>&& other)
	{
		MoveFrom(std::move(other), Indices());
		return *this;
	}

	template <size_t Index>
	constexpr typename TupleElement<Index, Types...>::Type& GetElement()
	{
		return static_cast<TupleLeaf<Index, typename TupleElement<Index, Types...>::Type>&>(mImpl).Value;
	}

	template <size_t Index>
	constexpr const typename TupleElement<Index, Types...>::Type& GetElement() const
	{
		return static_cast<const TupleLeaf<Index, typename TupleElement<Index, Types...>::Type>&>(mImpl).Value;
	}

	template <typename T>
	constexpr T& GetElement()
	{
		static_assert(IsInTuple<T, Tuple>, "Tuple does not contain an element of this type");
		return GetElement<FindTypeElementIndex<T, Tuple>::value>();
	}

	template <typename T>
	constexpr const T& GetElement() const
	{
		static_assert(IsInTuple<T, Tuple>, "Tuple does not contain an element of this type");
		return GetElement<FindTypeElementIndex<T, Tuple>::value>();
	}

	CR_FORCEINLINE constexpr size_t Size() const
	{
		return sizeof...(Types);
	}

	constexpr bool operator==(const Tuple& other) const
		requires(std::equality_comparable<Types> && ...)
	{
		return Equal(other, Indices());
	}

	constexpr bool operator<(const Tuple& other) const
	{
		return Less<0>(other);
	}

	constexpr bool operator>(const Tuple& other) const
	{
		return other < *this;
	}

	constexpr bool operator<=(const Tuple& other) const
	{
		return !(other < *this);
	}

	constexpr bool operator>=(const Tuple& other) const
	{
		return !(*this < other);
	}

private:
	template <typename Other, size_t... Index>
	constexpr void AssignFrom(const Other& other, TupleIndices<Index...>)
	{
		((GetElement<Index>() = other.template GetElement<Index>()), ...);
	}

	template <typename... Others, size_t... Index>
	constexpr void MoveFrom(Tuple<Others...>&& other, TupleIndices<Index...>)
	{
		((GetElement<Index>() = std::forward<typename TupleElement<Index, Others...>::Type>(
			  other.template GetElement<Index>())),
		 ...);
	}

	template <size_t... Index>
	constexpr bool Equal(const Tuple& other, TupleIndices<Index...>) const
	{
		return ((GetElement<Index>() == other.template GetElement<Index>()) && ...);
	}

	template <size_t Index>
	constexpr bool Less(const Tuple& other) const
	{
		if constexpr (Index == sizeof...(Types))
		{
			return false;
		}
		else
		{
			if (GetElement<Index>() < other.template GetElement<Index>())
			{
				return true;
			}

			if (other.template GetElement<Index>() < GetElement<Index>())
			{
				return false;
			}

			return Less<Index + 1>(other);
		}
	}

	Tuple_Impl<Indices, Types...> mImpl;
};

template <typename T>
struct IsTuple : std::false_type
{
};

template <typename... Types>
struct IsTuple<Tuple<Types...>> : std::true_type
{
	using TupleType = Tuple<Types...>;

	template <size_t Index>
	using TypeAtIndex = typename TupleElement<Index, Types...>::Type;

	static constexpr size_t size = sizeof...(Types);
};

template <size_t Index, typename... Types>
constexpr typename TupleElement<Index, Types...>::Type& get(Tuple<Types...>& tuple) noexcept
{
	return tuple.template GetElement<Index>();
}

template <size_t Index, typename... Types>
constexpr const typename TupleElement<Index, Types...>::Type& get(const Tuple<Types...>& tuple) noexcept
{
	return tuple.template GetElement<Index>();
}

template <size_t Index, typename... Types>
constexpr typename TupleElement<Index, Types...>::Type&& get(Tuple<Types...>&& tuple) noexcept
{
	return std::forward<typename TupleElement<Index, Types...>::Type>(tuple.template GetElement<Index>());
}

template <size_t Index, typename... Types>
constexpr const typename TupleElement<Index, Types...>::Type&& get(const Tuple<Types...>&& tuple) noexcept
{
	return std::forward<const typename TupleElement<Index, Types...>::Type>(tuple.template GetElement<Index>());
}

template <typename... Types>
constexpr Tuple<std::decay_t<Types>...> MakeTuple(Types&&... values)
{
	return Tuple<std::decay_t<Types>...>(std::forward<Types>(values)...);
}

template <typename... Types>
constexpr Tuple<Types&...> Tie(Types&... values)
{
	return Tuple<Types&...>(values...);
}

template <typename... Types>
constexpr Tuple<Types&&...> ForwardAsTuple(Types&&... values)
{
	return Tuple<Types&&...>(std::forward<Types>(values)...);
}

template <typename... FirstTypes, size_t... FirstIndices, typename... SecondTypes, size_t... SecondIndices>
constexpr Tuple<FirstTypes..., SecondTypes...> ConcatTuples_Impl(
	const Tuple<FirstTypes...>& first,
	TupleIndices<FirstIndices...>,
	const Tuple<SecondTypes...>& second,
	TupleIndices<SecondIndices...>)
{
	return Tuple<FirstTypes..., SecondTypes...>(
		first.template GetElement<FirstIndices>()...,
		second.template GetElement<SecondIndices>()...);
}

template <typename... FirstTypes, typename... SecondTypes>
constexpr Tuple<FirstTypes..., SecondTypes...>
ConcatTuples(const Tuple<FirstTypes...>& first, const Tuple<SecondTypes...>& second)
{
	return ConcatTuples_Impl(
		first,
		typename MakeTupleIndices<sizeof...(FirstTypes)>::Type(),
		second,
		typename MakeTupleIndices<sizeof...(SecondTypes)>::Type());
}

template <typename Function, typename TupleType, size_t... Index>
constexpr decltype(auto) Apply_Impl(Function&& function, TupleType&& tuple, TupleIndices<Index...>)
{
	return std::forward<Function>(function)(get<Index>(std::forward<TupleType>(tuple))...);
}

template <typename Function, typename TupleType>
constexpr decltype(auto) Apply(Function&& function, TupleType&& tuple)
{
	return Apply_Impl(
		std::forward<Function>(function),
		std::forward<TupleType>(tuple),
		typename std::remove_cvref_t<TupleType>::Indices());
}

} // namespace CR

template <typename... Types>
struct std::tuple_size<CR::Tuple<Types...>> : std::integral_constant<size_t, sizeof...(Types)>
{
};

template <size_t Index, typename... Types>
struct std::tuple_element<Index, CR::Tuple<Types...>>
{
	using type = typename CR::TupleElement<Index, Types...>::Type;
};
