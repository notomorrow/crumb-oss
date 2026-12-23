// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>

#include <Shared/DeathTest.hpp>

#include <atomic>
#include <thread>

using namespace CR;

namespace {

SpinLock gLiveLock;
Array<void*> gLiveAllocations;
std::atomic<int32> gBadFrees = 0;


struct CheckingAllocator
{
	void* Allocate(size_t size, size_t alignment)
	{
		void* memory = DynamicAllocator().Allocate(size, alignment);
		UniqueLock lock(gLiveLock);
		gLiveAllocations.PushBack(memory);

		return memory;
	}

	void Free(void* pointer)
	{
		{
			UniqueLock lock(gLiveLock);

			if (!gLiveAllocations.Remove(pointer))
			{
				gBadFrees.fetch_add(1);
				return;
			}
		}

		DynamicAllocator().Free(pointer);
	}
};

size_t LiveAllocations()
{
	UniqueLock lock(gLiveLock);
	return gLiveAllocations.Size();
}

std::atomic<int32> gDestroyed = 0;

struct First
{
	virtual ~First() = default;

	int64 FirstValue = 1;
};

struct Second
{
	virtual ~Second()
	{
		gDestroyed.fetch_add(1);
	}

	int64 SecondValue = 2;
};

struct Both : First, Second
{
	int64 BothValue = 3;
};

struct Counted
{
	explicit Counted(int32 value) : Value(value) {}

	~Counted()
	{
		gDestroyed.fetch_add(1);
	}

	int32 Value = 0;
};

struct PlainBase
{
	int32 Value = 0;
};

struct PlainDerived : PlainBase
{
	Array<int32> Values;
};

} // namespace

static_assert(sizeof(UniquePtr<int>) == sizeof(void*));
static_assert(sizeof(UniquePtr<int, CheckingAllocator>) == sizeof(void*));
static_assert(IsStatelessAllocator<CheckingAllocator>);
static_assert(!std::is_constructible_v<UniquePtr<PlainBase>, UniquePtr<PlainDerived>&&>);
static_assert(!std::is_constructible_v<UniquePtr<PlainBase>, PlainDerived*>);
static_assert(std::is_nothrow_constructible_v<UniquePtr<Second>, UniquePtr<Both>&&>);

TEST_CASE("UniquePtr builds and frees through its allocator")
{
	gDestroyed = 0;
	gBadFrees = 0;

	{
		UniquePtr<Counted, CheckingAllocator> pointer = MakeUnique<Counted, CheckingAllocator>(4);
		CHECK(pointer->Value == 4);
		CHECK(LiveAllocations() == 1);

		pointer.Emplace(5);
		CHECK((*pointer).Value == 5);
		CHECK(gDestroyed.load() == 1);
		CHECK(LiveAllocations() == 1);
	}

	CHECK(gDestroyed.load() == 2);
	CHECK(LiveAllocations() == 0);
	CHECK(gBadFrees.load() == 0);
}

TEST_CASE("An empty UniquePtr holds nothing and frees nothing")
{
	gBadFrees = 0;
	UniquePtr<Counted, CheckingAllocator> pointer;
	CHECK_FALSE(pointer);
	CHECK(pointer == nullptr);
	CHECK(pointer.Get() == nullptr);

	pointer.Reset();
	CHECK(LiveAllocations() == 0);
	CHECK(gBadFrees.load() == 0);
}

TEST_CASE("A UniquePtr moves to a base that starts at the object's address")
{
	gDestroyed = 0;
	gBadFrees = 0;

	{
		struct Leaf : Second
		{
		};

		UniquePtr<Leaf, CheckingAllocator> leaf = MakeUnique<Leaf, CheckingAllocator>();
		Leaf* address = leaf.Get();
		UniquePtr<Second, CheckingAllocator> base = std::move(leaf);

		CHECK(base.Get() == address);
		CHECK_FALSE(leaf);
	}

	CHECK(gDestroyed.load() == 1);
	CHECK(gBadFrees.load() == 0);
}

TEST_CASE("A UniquePtr refuses a base at a nonzero offset in every build")
{
	CHECK(Asserts("only converts to a base that starts at the object's address", [] {
		UniquePtr<Both, CheckingAllocator> both = MakeUnique<Both, CheckingAllocator>();
		UniquePtr<Second, CheckingAllocator> second = std::move(both);
		(void)second;
	}));
}

TEST_CASE("A UniquePtr refuses a raw pointer to a base at a nonzero offset in every build")
{
	CHECK(Asserts("only converts to a base that starts at the object's address", [] {
		CheckingAllocator allocator;
		UniquePtr<Second, CheckingAllocator> second(New<Both>(allocator));
	}));

	CHECK(Asserts("only converts to a base that starts at the object's address", [] {
		CheckingAllocator allocator;
		UniquePtr<Second, CheckingAllocator> second;
		second.Reset(New<Both>(allocator));
	}));
}

TEST_CASE("UniquePtr<void> destroys its value once through the right allocator")
{
	gDestroyed = 0;
	gBadFrees = 0;

	{
		UniquePtr<void> any = MakeUnique<Counted, CheckingAllocator>(6);
		CHECK(static_cast<Counted*>(any.Get())->Value == 6);

		UniquePtr<void> moved = std::move(any);
		CHECK_FALSE(any);
		CHECK(moved);
	}

	CHECK(gDestroyed.load() == 1);
	CHECK(LiveAllocations() == 0);
	CHECK(gBadFrees.load() == 0);
}
