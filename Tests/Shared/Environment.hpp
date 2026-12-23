// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <cstdlib>
#include <string>

namespace CR {



inline std::string GetEnvironmentValue(const char* name)
{
#if defined(_WIN32)
	char* value = nullptr;
	size_t length = 0;
	_dupenv_s(&value, &length, name);
	std::string result = value != nullptr ? value : "";
	std::free(value);

	return result;
#else
	const char* value = std::getenv(name);

	return value != nullptr ? value : "";
#endif
}

} // namespace CR
