// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Containers/String.hpp>

#include <algorithm>
#include <format>
#include <string_view>

namespace CR {

size_t FormattedSize(StringView format, std::format_args args);
size_t FormatInto(char* destination, size_t size, StringView format, std::format_args args);

template <size_t N, typename... Args>
StringView FormatIntoBuffer(char (&destination)[N], std::format_string<Args...> format, Args&&... args)
{
	const size_t size = FormatInto(destination, N, format.get(), std::make_format_args(args...));

	return StringView(destination, std::min(size, N));
}

template <IsContainerAllocator A>
void VFormatTo(BasicString<A>& out, StringView format, std::format_args args)
{
	const size_t size = FormattedSize(format, args);

	if (size == 0)
	{
		return;
	}

	if (out.Size() + size > out.Capacity())
	{
		String formatted;
		formatted.Reserve(size);
		const size_t written = FormatInto(formatted.AppendUninitialized(size), size, format, args);
		CR_ASSERT(written == size, "A second format pass came out a different size than the first");
		out.Append(formatted.View());

		return;
	}

	const size_t written = FormatInto(out.Data() + out.Size(), size, format, args);
	CR_ASSERT(written == size, "A second format pass came out a different size than the first");
	out.AppendUninitialized(size);
}

template <IsContainerAllocator A, typename... Args>
void FormatTo(BasicString<A>& out, std::format_string<Args...> format, Args&&... args)
{
	const auto store = std::make_format_args(args...);
	VFormatTo(out, format.get(), store);
}

template <IsContainerAllocator A = DefaultStringAllocator, typename... Args>
BasicString<A> Format(std::format_string<Args...> format, Args&&... args)
{
	const auto store = std::make_format_args(args...);
	char stack_buffer[512];
	const size_t size = FormatInto(stack_buffer, sizeof(stack_buffer), format.get(), store);

	if (size == 0)
	{
		return BasicString<A>();
	}

	if (size <= sizeof(stack_buffer))
	{
		return BasicString<A>(StringView(stack_buffer, size));
	}

	BasicString<A> result;
	result.Reserve(size);
	const size_t written = FormatInto(result.AppendUninitialized(size), size, format.get(), store);
	CR_ASSERT(written == size, "A second format pass came out a different size than the first");

	return result;
}

template <typename First, typename... Rest>
void ReportAssertFailure(
	const char* expression,
	const char* file,
	int line,
	std::format_string<First, Rest...> format,
	First&& first,
	Rest&&... rest)
{
	const auto store = std::make_format_args(first, rest...);

	String message;
	VFormatTo(message, format.get(), store);

	ReportAssertFailure(expression, file, line, message.CStr());
}

template <typename First, typename... Rest>
[[noreturn]] void AssertFailed(
	const char* expression,
	const char* file,
	int line,
	std::format_string<First, Rest...> format,
	First&& first,
	Rest&&... rest)
{
	const auto store = std::make_format_args(first, rest...);

	String message;
	VFormatTo(message, format.get(), store);

	AssertFailed(expression, file, line, message.CStr());
}

} // namespace CR

template <>
struct std::formatter<CR::StringView, char> : std::formatter<std::string_view, char>
{
	template <typename Context>
	auto format(CR::StringView text, Context& context) const
	{
		return std::formatter<std::string_view, char>::format(text, context);
	}
};

template <CR::IsContainerAllocator A>
struct std::formatter<CR::BasicString<A>, char> : std::formatter<CR::StringView, char>
{
};
