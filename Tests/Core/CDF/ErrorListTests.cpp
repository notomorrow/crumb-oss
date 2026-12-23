// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/CDF/CDFDocument.hpp>
#include <Core/CDF/CompilerError.hpp>

#include <Shared/Deadline.hpp>

using namespace CR;

TEST_CASE("The error list keeps its first problems and notes once that it dropped the rest")
{
	ErrorList errors;
	SourceLocation location;

	for (int32 line = 1; line <= 1500; ++line)
	{
		location.Line = line;
		errors.AddWarning(location, "Odd value");
	}

	CHECK_FALSE(errors.HasErrors());

	location.Line = 2000;
	errors.AddError(location, "Bad value");

	REQUIRE(errors.Size() == ErrorList::kMaxErrors + 1);
	CHECK(errors.HasErrors());
	CHECK(errors.GetErrors()[ErrorList::kMaxErrors].Level == EErrorLevel::Warning);
	CHECK(errors.GetErrors()[ErrorList::kMaxErrors].Line == 1001);
	CHECK(errors.GetErrors()[ErrorList::kMaxErrors - 1].Line == 1000);
}

TEST_CASE("A file of nothing but bad characters reads quickly and lists a capped number of problems")
{
	String source;
	String line;

	for (int32 index = 0; index < 100; ++index)
	{
		line.Append(StringView("@"));
	}

	line.Append(StringView("\n"));

	for (int32 index = 0; index < 3000; ++index)
	{
		source.Append(line.View());
	}

	const Deadline deadline(std::chrono::seconds(2));
	ErrorList errors;
	ReadCDFDocument(source.View(), "At.cdf", errors);

	CHECK_FALSE(deadline.Passed());
	CHECK(errors.HasErrors());
	CHECK(errors.Size() == ErrorList::kMaxErrors + 1);
}

TEST_CASE("A repeat of a kept problem past the limit is still dropped as a repeat")
{
	ErrorList errors;
	SourceLocation location;

	for (int32 line = 1; line <= int32(ErrorList::kMaxErrors); ++line)
	{
		location.Line = line;
		errors.AddWarning(location, "Odd value");
	}

	location.Line = 1;
	errors.AddWarning(location, "Odd value");

	CHECK(errors.Size() == ErrorList::kMaxErrors);
	CHECK_FALSE(errors.HasErrors());
}
