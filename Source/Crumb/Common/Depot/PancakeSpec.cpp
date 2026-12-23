// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/PancakeSpec.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

namespace CR {

namespace {

bool IsAsciiLetterOrDigit(char character)
{
	return (character >= 'a' && character <= 'z') ||
	       (character >= 'A' && character <= 'Z') ||
	       (character >= '0' && character <= '9');
}

Result<> ValidatePancakeName(StringView kind, StringView text)
{
	if (text.IsEmpty())
	{
		return CR_MAKE_ERROR("A {} can't be empty", kind);
	}

	if (text.Size() > kMaxPancakeNameSize)
	{
		return CR_MAKE_ERROR("The {} is {} bytes, more than the {} allowed", kind, text.Size(), kMaxPancakeNameSize);
	}

	if (!IsAsciiLetterOrDigit(text[0]))
	{
		return CR_MAKE_ERROR("The {} '{}' must start with a letter or a digit", kind, text);
	}

	for (const char character : text)
	{
		const bool allowed = IsAsciiLetterOrDigit(character) || character == '.' || character == '_' || character == '-' || character == '+';

		if (!allowed)
		{
			return CR_MAKE_ERROR("The {} '{}' may hold only letters, digits and . _ - +", kind, text);
		}
	}

	return ValidatePathSegment(text);
}

} // namespace

Result<> ValidateStackName(StringView name)
{
	return ValidatePancakeName("stack name", name);
}

Result<> ValidatePancakeVersion(StringView version)
{
	return ValidatePancakeName("version", version);
}

Result<PancakeSpec> PancakeSpec::Parse(StringView text)
{
	const size_t at = text.Find('@');

	PancakeSpec spec;
	spec.Stack = text.Substring(0, at);
	CR_TRY(ValidateStackName(spec.Stack.View()));

	if (at != kInvalidIndex)
	{
		spec.Version = text.Substring(at + 1);
		CR_TRY(ValidatePancakeVersion(spec.Version.View()));
	}

	return spec;
}

String PancakeSpec::ToString() const
{
	return Version.IsEmpty() ? Stack : Format("{}@{}", Stack, Version);
}

} // namespace CR
