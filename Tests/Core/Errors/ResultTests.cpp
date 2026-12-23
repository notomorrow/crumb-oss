// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <cstring>
#include <type_traits>

namespace {

using namespace CR;

class ParseError : public Error
{
public:
	ParseError(Error error, uint32 line) : Error(std::move(error)), mLine(line) {}

	uint32 Line() const
	{
		return mLine;
	}

private:
	uint32 mLine = 0;
};

Result<int> ParseDigit(StringView text)
{
	if (text.IsEmpty())
	{
		return CR_MAKE_ERROR("Expected a digit");
	}

	if (text[0] < '0' || text[0] > '9')
	{
		return CR_MAKE_ERROR("'{}' is not a digit", text[0]);
	}

	return text[0] - '0';
}

Result<int, ParseError> ParseDigitOnLine(StringView text, uint32 line)
{
	const Result<int> digit = ParseDigit(text);

	if (!digit)
	{
		return ParseError(digit.error(), line);
	}

	return *digit;
}

Result<int> AddDigits(StringView left, StringView right)
{
	CR_TRY_ASSIGN(const int first, ParseDigit(left));
	CR_TRY_ASSIGN(const int second, ParseDigit(right));

	return first + second;
}

Result<> CheckDigits(StringView left, StringView right)
{
	CR_TRY(ParseDigit(left));
	CR_TRY(ParseDigit(right));

	return {};
}

Result<int> FirstLineDigit(StringView text)
{
	CR_TRY_ASSIGN(const int digit, ParseDigitOnLine(text, 1));

	return digit;
}

} // namespace

TEST_CASE("Result holds a value or an error")
{
	const Result<int> digit = ParseDigit("7");
	REQUIRE(digit.has_value());
	CHECK(*digit == 7);

	const Result<int> letter = ParseDigit("x");
	REQUIRE_FALSE(letter.has_value());
	CHECK(letter.error().Message() == "'x' is not a digit");

	const Result<> nothing;
	CHECK(nothing.has_value());
}

TEST_CASE("CR_MAKE_ERROR records where the error was made")
{
	const Result<int> empty = ParseDigit("");
	REQUIRE_FALSE(empty.has_value());

	const std::source_location& location = empty.error().Location();
	CHECK(std::strstr(location.file_name(), "ResultTests.cpp") != nullptr);
	CHECK(location.line() > 0);
	CHECK(std::strstr(location.function_name(), "ParseDigit") != nullptr);
}

TEST_CASE("CR_TRY returns the first error and passes success through")
{
	CHECK(CheckDigits("1", "2").has_value());

	const Result<> failed = CheckDigits("1", "?");
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Message() == "'?' is not a digit");
}

TEST_CASE("CR_TRY_ASSIGN binds values and returns errors")
{
	const Result<int> sum = AddDigits("3", "4");
	REQUIRE(sum.has_value());
	CHECK(*sum == 7);

	const Result<int> failed = AddDigits("z", "4");
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Message() == "'z' is not a digit");
}

TEST_CASE("A subsystem error type derives from Error")
{
	const Result<int, ParseError> failed = ParseDigitOnLine("q", 12);
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Line() == 12);
	CHECK(failed.error().Message() == "'q' is not a digit");

	const Result<int> passed_up = FirstLineDigit("q");
	REQUIRE_FALSE(passed_up.has_value());
	CHECK(passed_up.error().Message() == "'q' is not a digit");

	CHECK(*FirstLineDigit("5") == 5);
}

TEST_CASE("Result's monadic functions take callbacks that return Result")
{
	const auto doubled = ParseDigit("4").transform([](int value) { return value * 2; });
	static_assert(std::is_same_v<std::remove_const_t<decltype(doubled)>, Result<int>>);
	REQUIRE(doubled.has_value());
	CHECK(*doubled == 8);

	const auto chained = ParseDigit("6").and_then([](int value) { return ParseDigit(value > 5 ? "1" : "x"); });
	static_assert(std::is_same_v<std::remove_const_t<decltype(chained)>, Result<int>>);
	REQUIRE(chained.has_value());
	CHECK(*chained == 1);

	const auto skipped = ParseDigit("x").and_then([](int value) -> Result<int> { return value; });
	CHECK(skipped.error().Message() == "'x' is not a digit");

	const auto recovered = ParseDigit("").or_else([](const Error&) -> Result<int> { return 0; });
	REQUIRE(recovered.has_value());
	CHECK(*recovered == 0);

	const auto renamed = ParseDigit("x").transform_error([](const Error& error) { return ParseError(error, 3); });
	static_assert(std::is_same_v<std::remove_const_t<decltype(renamed)>, Result<int, ParseError>>);
	CHECK(renamed.error().Line() == 3);

	CHECK(ParseDigit("").value_or(-1) == -1);
}

TEST_CASE("Result adds nothing to std::expected")
{
	static_assert(std::is_base_of_v<std::expected<int, Error>, Result<int>>);
	static_assert(sizeof(Result<int>) == sizeof(std::expected<int, Error>));
	static_assert(sizeof(Result<>) == sizeof(std::expected<void, Error>));
}
