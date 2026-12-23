// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashSet.hpp>
#include <Core/Utilities/UUID.hpp>

namespace {

using namespace CR;

uint64 VersionOf(const UUID& id)
{
	return (id.Data0 >> 12) & 0xF;
}

uint64 VariantOf(const UUID& id)
{
	return id.Data1 >> 62;
}

} // namespace

TEST_CASE("A UUID writes its two halves as hex in order and reads them back")
{
	const UUID id(0x0123456789ABCDEFull, 0xFEDCBA9876543210ull);
	CHECK(id.ToString().View() == StringView("01234567-89ab-cdef-fedc-ba9876543210"));
	CHECK(UUID(StringView("01234567-89AB-CDEF-FEDC-BA9876543210")) == id);
	CHECK(UUID(id.ToString().View()) == id);
}

TEST_CASE("Text that isn't a UUID reads as Invalid")
{
	CHECK(UUID(StringView()) == UUID::Invalid());
	CHECK(UUID(StringView("01234567-89ab-cdef-fedc-ba987654321")) == UUID::Invalid());
	CHECK(UUID(StringView("01234567x89ab-cdef-fedc-ba9876543210")) == UUID::Invalid());
	CHECK(UUID(StringView("0123456g-89ab-cdef-fedc-ba9876543210")) == UUID::Invalid());
}

TEST_CASE("Random UUIDs are version 4 and differ")
{
	HashSet<UUID> seen;

	for (uint32 index = 0; index < 1000; ++index)
	{
		const UUID id;
		CHECK(VersionOf(id) == 4);
		CHECK(VariantOf(id) == 2);
		CHECK(seen.Insert(id));
	}
}

TEST_CASE("FromName gives the same version 8 UUID for the same name")
{
	const UUID first = UUID::FromName("Level/Entry");
	CHECK(first == UUID::FromName("Level/Entry"));
	CHECK(first != UUID::FromName("Level/Exit"));
	CHECK(VersionOf(first) == 8);
	CHECK(VariantOf(first) == 2);
}

TEST_CASE("UUIDs order by their first half, then their second")
{
	CHECK(UUID(1, 9) < UUID(2, 0));
	CHECK(UUID(1, 1) < UUID(1, 2));
	CHECK(UUID(1, 2) >= UUID(1, 2));
	CHECK(UUID(2, 0) > UUID(1, 9));
	CHECK(UUID(1, 2) <= UUID(1, 2));
}
