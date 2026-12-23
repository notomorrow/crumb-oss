// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashMap.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Memory/FixedAllocator.hpp>
#include <Core/Memory/InlineAllocator.hpp>
#include <Shared/DeathTest.hpp>

namespace {

using namespace CR;

struct MissingFree
{
	void* Allocate(size_t, size_t)
	{
		return nullptr;
	}
};

struct WrongAllocateResult
{
	int Allocate(size_t, size_t)
	{
		return 0;
	}

	void Free(void*) {}
};

struct NoStorage
{
	void* Allocate(size_t, size_t)
	{
		return nullptr;
	}

	void Free(void*) {}
};

struct NotDefaultConstructible
{
	explicit NotDefaultConstructible(int) {}

	template <typename T>
	using Allocation = DynamicAllocation<T>;

	void* Allocate(size_t, size_t)
	{
		return nullptr;
	}

	void Free(void*) {}
};

struct StatefulAllocator
{
	template <typename T>
	using Allocation = DynamicAllocation<T>;

	void* Allocate(size_t size, size_t alignment)
	{
		return DynamicAllocator().Allocate(size, alignment);
	}

	void Free(void* pointer)
	{
		DynamicAllocator().Free(pointer);
	}

	int Count = 0;
};

static_assert(IsContainerAllocator<DynamicAllocator>);
static_assert(IsContainerAllocator<InlineAllocator<4>>);

static_assert(!IsRawAllocator<MissingFree>);
static_assert(!IsRawAllocator<WrongAllocateResult>);
static_assert(IsRawAllocator<NoStorage>);
static_assert(!IsContainerAllocator<NoStorage>);
static_assert(!IsContainerAllocator<NotDefaultConstructible>);
static_assert(!IsContainerAllocator<StatefulAllocator>, "An allocator with a data member is not allowed");
static_assert(IsRawAllocator<StatefulAllocator>);

static_assert(sizeof(DynamicAllocator) == 1, "DynamicAllocator stores nothing");
static_assert(sizeof(InlineAllocator<4>) == 1, "InlineAllocator stores nothing");

struct alignas(32) Wide
{
	float32 Values[8];
};

struct StatefulFallback
{
	void* Allocate(size_t size, size_t alignment);
	void Free(void* pointer);

	int State = 0;
};

template <typename Fallback>
concept IsInlineFallbackAccepted = requires { typename InlineAllocator<4, Fallback>::template Allocation<int>; };

static_assert(IsInlineFallbackAccepted<DynamicAllocator>);
static_assert(!IsInlineFallbackAccepted<StatefulFallback>);
static_assert(!IsInlineFallbackAccepted<int>);

} // namespace

TEST_CASE("DynamicAllocator returns aligned memory and frees it")
{
	DynamicAllocator allocator;

	for (size_t alignment = 1; alignment <= 4096; alignment *= 2)
	{
		void* pointer = allocator.Allocate(100, alignment);
		REQUIRE(pointer != nullptr);
		CHECK(IsAligned(pointer, alignment));
		allocator.Free(pointer);
	}
	allocator.Free(nullptr);
}

TEST_CASE("DynamicAllocation sizes storage through its allocator")
{
	DynamicAllocator allocator;
	DynamicAllocation<Wide> storage;
	CHECK(storage.GetBuffer() == nullptr);
	CHECK(storage.GetCapacity() == 0);
	CHECK_FALSE(storage.IsInline());

	storage.Allocate(allocator, 0);
	CHECK(storage.GetBuffer() == nullptr);

	storage.Allocate(allocator, 10);
	REQUIRE(storage.GetBuffer() != nullptr);
	CHECK(storage.GetCapacity() == 10);
	CHECK(IsAligned(storage.GetBuffer(), alignof(Wide)));

	DynamicAllocation<Wide> moved(std::move(storage));
	CHECK(storage.GetBuffer() == nullptr);
	CHECK(moved.GetCapacity() == 10);
	moved.Free(allocator);
	CHECK(moved.GetBuffer() == nullptr);
}

TEST_CASE("InlineAllocation stays inline up to N and spills past it")
{
	InlineAllocator<4> allocator;
	InlineAllocator<4>::Allocation<Wide> storage;
	CHECK(storage.IsInline());
	CHECK(storage.GetCapacity() == 4);
	CHECK(IsAligned(storage.GetBuffer(), alignof(Wide)));

	storage.Allocate(allocator, 4);
	CHECK(storage.IsInline());
	const std::byte* inline_buffer = reinterpret_cast<const std::byte*>(storage.GetBuffer());
	CHECK(inline_buffer >= reinterpret_cast<const std::byte*>(&storage));
	CHECK(inline_buffer < reinterpret_cast<const std::byte*>(&storage) + sizeof(storage));
	storage.Free(allocator);

	storage.Allocate(allocator, 9);
	CHECK_FALSE(storage.IsInline());
	CHECK(storage.GetCapacity() == 9);
	CHECK(IsAligned(storage.GetBuffer(), alignof(Wide)));
	storage.Free(allocator);
	CHECK(storage.IsInline());
}

TEST_CASE("DynamicAllocation hands its buffer over and adopts one")
{
	DynamicAllocator allocator;
	DynamicAllocation<Wide> storage;
	storage.Allocate(allocator, 6);
	Wide* buffer = storage.GetBuffer();

	Wide* released = storage.Release();
	CHECK(released == buffer);
	CHECK(storage.GetBuffer() == nullptr);
	CHECK(storage.GetCapacity() == 0);

	DynamicAllocation<Wide> adopter;
	adopter.TakeOwnership(released, 6);
	CHECK(adopter.GetBuffer() == buffer);
	CHECK(adopter.GetCapacity() == 6);
	adopter.Free(allocator);
}

TEST_CASE("InlineAllocation hands over only a heap buffer")
{
	InlineAllocator<2> allocator;
	InlineAllocator<2>::Allocation<Wide> storage;

	storage.Allocate(allocator, 2);
	CHECK(storage.Release() == nullptr);
	CHECK(storage.IsInline());
	storage.Free(allocator);

	storage.Allocate(allocator, 5);
	Wide* heap = storage.GetBuffer();

	Wide* released = storage.Release();
	CHECK(released == heap);
	CHECK(storage.IsInline());
	CHECK(storage.GetCapacity() == 2);

	InlineAllocator<2>::Allocation<Wide> adopter;
	adopter.TakeOwnership(released, 5);
	CHECK_FALSE(adopter.IsInline());
	CHECK(adopter.GetBuffer() == heap);
	CHECK(adopter.GetCapacity() == 5);
	adopter.Free(allocator);
	CHECK(adopter.IsInline());
}

TEST_CASE("FixedAllocation holds exactly N elements inside itself, aligned as asked")
{
	FixedAllocator<20, 16> allocator;
	FixedAllocator<20, 16>::Allocation<std::byte> storage;

	CHECK(storage.IsInline());
	CHECK(storage.GetCapacity() == 20);
	CHECK(IsAligned(storage.GetBuffer(), 16));

	storage.Allocate(allocator, 20);
	const std::byte* buffer = storage.GetBuffer();
	CHECK(buffer >= reinterpret_cast<const std::byte*>(&storage));
	CHECK(buffer + 20 <= reinterpret_cast<const std::byte*>(&storage) + sizeof(storage));
	storage.Free(allocator);
	CHECK(storage.GetCapacity() == 20);

	FixedAllocator<3>::Allocation<Wide> wide;
	CHECK(wide.GetCapacity() == 3);
	CHECK(IsAligned(wide.GetBuffer(), alignof(Wide)));
}

#if CR_ASSERTS
TEST_CASE("FixedAllocation asserts past N and FixedAllocator hands out no raw memory")
{
	CHECK(Asserts("Fixed storage asked for more than it holds", [] {
		FixedAllocator<4> allocator;
		FixedAllocator<4>::Allocation<uint32> storage;
		storage.Allocate(allocator, 5);
	}));
	CHECK_FALSE(Asserts("Fixed storage asked for more than it holds", [] {
		FixedAllocator<4> allocator;
		FixedAllocator<4>::Allocation<uint32> storage;
		storage.Allocate(allocator, 4);
	}));
	CHECK(Asserts("FixedAllocator has no heap to allocate from", [] { (void)FixedAllocator<4>().Allocate(8, 8); }));
}
#endif

TEST_CASE("New and Delete construct and destroy through an allocator")
{
	struct Counted
	{
		int* pDestroyed;
		int Value;

		~Counted()
		{
			++*pDestroyed;
		}
	};

	int destroyed = 0;
	DynamicAllocator allocator;
	Counted* object = New<Counted>(allocator, &destroyed, 42);
	CHECK(object->Value == 42);
	Delete(allocator, object);
	CHECK(destroyed == 1);
	Delete(allocator, static_cast<Counted*>(nullptr));
	CHECK(destroyed == 1);
}
