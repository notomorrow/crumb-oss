// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileLock.hpp>
#include <Shared/TempPath.hpp>

#include <utility>

using namespace CR;

TEST_CASE("FileLock: only one holder at a time, until it lets go")
{
	TempPath folder("FileLock", true);
	const String path = folder.Sub("Build.lock");

	Result<Optional<FileLock>> first = FileLock::TryAcquire(path.View());
	REQUIRE(first.has_value());
	REQUIRE(first->HasValue());
	CHECK((*first)->IsHeld());

	Result<Optional<FileLock>> second = FileLock::TryAcquire(path.View());
	REQUIRE(second.has_value());
	CHECK_FALSE(second->HasValue());

	FileLock moved = std::move(**first);
	CHECK(moved.IsHeld());
	CHECK_FALSE((*first)->IsHeld());
	second = FileLock::TryAcquire(path.View());
	REQUIRE(second.has_value());
	CHECK_FALSE(second->HasValue());

	moved.Release();
	CHECK_FALSE(moved.IsHeld());
	second = FileLock::TryAcquire(path.View());
	REQUIRE(second.has_value());
	CHECK(second->HasValue());
}

TEST_CASE("FileLock: a lock in a missing folder is an error, not a held lock")
{
	TempPath folder("FileLockMissing", true);
	CHECK_FALSE(FileLock::TryAcquire(folder.Sub("Nowhere/Build.lock").View()).has_value());
}
