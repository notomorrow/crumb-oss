// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Utilities/UUID.hpp>

#include <random>

namespace CR {

namespace {

constexpr uint64 kVersionMask = 0xF000ull;
constexpr uint64 kVariantMask = 0xC000000000000000ull;
constexpr uint64 kVariant = 0x8000000000000000ull;
constexpr char kHexDigits[] = "0123456789abcdef";

std::mt19937_64 MakeSeededEngine()
{
	std::random_device device;
	std::seed_seq seed{device(), device(), device(), device(), device(), device(), device(), device()};

	return std::mt19937_64(seed);
}

uint64 RandomNumber()
{
	static thread_local std::mt19937_64 tEngine = MakeSeededEngine();

	return tEngine();
}

UUID WithVersion(UUID id, uint64 version)
{
	id.Data0 = (id.Data0 & ~kVersionMask) | (version << 12);
	id.Data1 = (id.Data1 & ~kVariantMask) | kVariant;

	return id;
}

bool IsDashPosition(size_t index)
{
	return index == 8 || index == 13 || index == 18 || index == 23;
}

int32 HexValue(char character)
{
	if (character >= '0' && character <= '9')
	{
		return character - '0';
	}

	if (character >= 'a' && character <= 'f')
	{
		return character - 'a' + 10;
	}

	if (character >= 'A' && character <= 'F')
	{
		return character - 'A' + 10;
	}

	return -1;
}

} // namespace

UUID::UUID() : UUID(WithVersion(UUID(RandomNumber(), RandomNumber()), 4)) {}

UUID::UUID(StringView text) : UUID(TryParse(text).GetOr(Invalid())) {}

Optional<UUID> UUID::TryParse(StringView text)
{
	if (text.Size() != kTextLength)
	{
		return {};
	}

	uint64 halves[2] = {};
	size_t digit = 0;

	for (size_t index = 0; index < kTextLength; ++index)
	{
		if (IsDashPosition(index))
		{
			if (text[index] != '-')
			{
				return {};
			}

			continue;
		}

		const int32 value = HexValue(text[index]);

		if (value < 0)
		{
			return {};
		}

		uint64& half = halves[digit / 16];
		half = (half << 4) | static_cast<uint64>(value);
		++digit;
	}

	return UUID(halves[0], halves[1]);
}

UUID UUID::FromName(StringView name)
{
	const uint64 first = HashChars(name);
	const uint64 second = HashChars(name, first ^ kHashSeed);

	return WithVersion(UUID(first, second), 8);
}

String UUID::ToString() const
{
	char text[kTextLength];
	WriteText(text);

	return StringView(text, kTextLength);
}

void UUID::WriteText(char (&out_text)[kTextLength]) const
{
	const uint64 halves[2] = {Data0, Data1};
	size_t digit = 0;

	for (size_t index = 0; index < kTextLength; ++index)
	{
		if (IsDashPosition(index))
		{
			out_text[index] = '-';
			continue;
		}

		const uint64 half = halves[digit / 16];
		const uint32 shift = static_cast<uint32>(60 - (digit % 16) * 4);
		out_text[index] = kHexDigits[(half >> shift) & 0xF];
		++digit;
	}
}

} // namespace CR
