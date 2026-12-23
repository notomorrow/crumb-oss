// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>

#include <source_location>
#include <utility>

namespace CR {

class Error
{
public:
	Error() = default;

	explicit Error(String message, std::source_location location = std::source_location::current())
		: mMessage(std::move(message)), mLocation(location)
	{
	}

	StringView Message() const
	{
		return mMessage.View();
	}

	const std::source_location& Location() const
	{
		return mLocation;
	}

private:
	String mMessage;
	std::source_location mLocation;
};

} // namespace CR

#define CR_MAKE_ERROR(format, ...) ::CR::Error(::CR::Format(format __VA_OPT__(, ) __VA_ARGS__))
