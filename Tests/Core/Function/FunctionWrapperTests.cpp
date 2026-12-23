// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/FunctionTraits.hpp>
#include <Core/FunctionWrapper.hpp>
#include <Core/TypeTraits.hpp>

#include <type_traits>

namespace {

using namespace CR;

struct Widget
{
	int Count = 0;
	float Weight = 0.0f;

	int GetCount() const
	{
		return Count;
	}

	const int& CountRef() const
	{
		return Count;
	}

	int Bump()
	{
		return ++Count;
	}

	int GetCountNoexcept() const noexcept
	{
		return Count;
	}
};

int Twice(int value)
{
	return value * 2;
}

int CountOf(const Widget& widget)
{
	return widget.Count;
}

void Increment(Widget& widget)
{
	++widget.Count;
}

using FreeTraits = FunctionTraits<int (*)(const Widget&, float)>;
static_assert(FreeTraits::kIsFunctionPointer);
static_assert(!FreeTraits::kIsMemberFunction);
static_assert(FreeTraits::kNumArgs == 2);
static_assert(std::is_same_v<FreeTraits::ReturnType, int>);
static_assert(std::is_same_v<FreeTraits::Arg<1>::Type, float>);

using ConstTraits = FunctionTraits<decltype(&Widget::GetCount)>;
static_assert(ConstTraits::kIsConstMemberFunction);
static_assert(!ConstTraits::kIsNonconstMemberFunction);
static_assert(std::is_same_v<ConstTraits::ThisType, Widget>);

using NonconstTraits = FunctionTraits<decltype(&Widget::Bump)>;
static_assert(NonconstTraits::kIsNonconstMemberFunction);
static_assert(!NonconstTraits::kIsConstMemberFunction);

static_assert(FunctionTraits<decltype(&Widget::GetCountNoexcept)>::kIsConstMemberFunction);

constexpr auto kLambda = [](const Widget& widget) { return widget.Count > 1; };
using LambdaTraits = FunctionTraits<decltype(kLambda)>;
static_assert(LambdaTraits::kIsFunctor);
static_assert(LambdaTraits::kNumArgs == 1);
static_assert(std::is_same_v<LambdaTraits::ReturnType, bool>);
static_assert(FunctionTraits<const decltype(kLambda)&>::kIsFunctor);

static_assert(std::is_same_v<NormalizedType<int (&)(int)>, int (*)(int)>);
static_assert(std::is_same_v<NormalizedType<int(int)>, int (*)(int)>);
static_assert(std::is_same_v<NormalizedType<const Widget&>, Widget>);

static_assert(FunctionWrapper<decltype(&Widget::Count)>{&Widget::Count}(Widget{3, 0.0f}) == 3);

} // namespace

TEST_CASE("FunctionWrapper reads a member object from a reference and a pointer")
{
	const FunctionWrapper<decltype(&Widget::Count)> count{&Widget::Count};
	Widget widget{4, 1.0f};
	const Widget& const_widget = widget;

	CHECK(count(widget) == 4);
	CHECK(count(const_widget) == 4);
	CHECK(count(&widget) == 4);
	CHECK(count(&const_widget) == 4);

	count(widget) = 9;
	CHECK(widget.Count == 9);
	static_assert(std::is_same_v<decltype(count(const_widget)), const int&>);
}

TEST_CASE("FunctionWrapper calls a const member function on references and pointers")
{
	const FunctionWrapper<decltype(&Widget::GetCount)> get{&Widget::GetCount};
	const Widget widget{7, 0.0f};

	CHECK(get(widget) == 7);
	CHECK(get(&widget) == 7);

	const FunctionWrapper<decltype(&Widget::GetCountNoexcept)> get_noexcept{&Widget::GetCountNoexcept};
	CHECK(get_noexcept(widget) == 7);
}

TEST_CASE("FunctionWrapper calls a non-const member function")
{
	const FunctionWrapper<decltype(&Widget::Bump)> bump{&Widget::Bump};
	Widget widget{1, 0.0f};

	CHECK(bump(widget) == 2);
	CHECK(bump(&widget) == 3);
	CHECK(widget.Count == 3);
}

TEST_CASE("FunctionWrapper gives the default value for a null pointer")
{
	const FunctionWrapper<decltype(&Widget::Count)> count{&Widget::Count};
	const FunctionWrapper<decltype(&Widget::Weight)> weight{&Widget::Weight};
	const FunctionWrapper<decltype(&Widget::GetCount)> get{&Widget::GetCount};
	const FunctionWrapper<decltype(&Widget::CountRef)> get_ref{&Widget::CountRef};
	const FunctionWrapper<decltype(&Widget::Bump)> bump{&Widget::Bump};
	const Widget* none = nullptr;
	Widget* none_mutable = nullptr;

	CHECK(count(none) == 0);
	CHECK(weight(none) == 0.0f);
	CHECK(get(none) == 0);
	CHECK(get_ref(none) == 0);
	CHECK(bump(none_mutable) == 0);

	const Widget widget{5, 0.0f};
	CHECK(get_ref(&widget) == 5);
}

TEST_CASE("FunctionWrapper calls function pointers by value, by reference and by const reference")
{
	const FunctionWrapper<int (*)(int)> twice{&Twice};
	const FunctionWrapper<int (*)(const Widget&)> count_of{&CountOf};
	const FunctionWrapper<void (*)(Widget&)> increment{&Increment};
	Widget widget{2, 0.0f};

	CHECK(twice(21) == 42);
	CHECK(count_of(widget) == 2);

	increment(widget);
	CHECK(widget.Count == 3);
}

TEST_CASE("FunctionWrapper forwards to a functor")
{
	int calls = 0;
	auto add = [&calls](int left, int right)
	{
		++calls;
		return left + right;
	};
	const FunctionWrapper<decltype(add)> wrapper{add};

	CHECK(wrapper(2, 3) == 5);
	CHECK(calls == 1);

	const FunctionWrapper<decltype(add)> copy = wrapper;
	CHECK(copy(1, 1) == 2);
	CHECK(calls == 2);
}

TEST_CASE("KeyBy_Identity returns its argument by reference")
{
	const int value = 11;

	CHECK(&KeyBy_Identity(value) == &value);
}
