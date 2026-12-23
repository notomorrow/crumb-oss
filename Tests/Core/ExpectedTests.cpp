// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <expected>

#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
#	error "Crumb builds with exceptions disabled"
#endif

namespace {

enum class EParseError
{
	Empty,
	NotDigit
};

std::expected<int, EParseError> ParseDigit(const char* text)
{
	if (text[0] == '\0')
	{
		return std::unexpected(EParseError::Empty);
	}

	if (text[0] < '0' || text[0] > '9')
	{
		return std::unexpected(EParseError::NotDigit);
	}
	return text[0] - '0';
}

std::expected<void, EParseError> CheckDigit(const char* text)
{
	if (!ParseDigit(text))
	{
		return std::unexpected(EParseError::NotDigit);
	}
	return {};
}

} // namespace

TEST_CASE("Expected holds a value or an error with exceptions disabled")
{
	const std::expected<int, EParseError> digit = ParseDigit("7");
	REQUIRE(digit.has_value());
	CHECK(*digit == 7);

	const std::expected<int, EParseError> empty = ParseDigit("");
	REQUIRE_FALSE(empty.has_value());
	CHECK(empty.error() == EParseError::Empty);

	CHECK(CheckDigit("3").has_value());
	CHECK(CheckDigit("x").error() == EParseError::NotDigit);
}

TEST_CASE("Expected monadic operations work with exceptions disabled")
{
	const auto doubled = ParseDigit("4").transform([](int value) { return value * 2; });
	REQUIRE(doubled.has_value());
	CHECK(*doubled == 8);

	const auto chained = ParseDigit("x").and_then([](int value) -> std::expected<int, EParseError> { return value; });
	CHECK(chained.error() == EParseError::NotDigit);

	const auto recovered = ParseDigit("").or_else([](EParseError) -> std::expected<int, EParseError> { return 0; });
	REQUIRE(recovered.has_value());
	CHECK(*recovered == 0);

	CHECK(ParseDigit("").value_or(-1) == -1);
}
