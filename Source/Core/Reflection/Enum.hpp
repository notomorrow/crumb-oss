// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Error.hpp>
#include <Core/MacroForEach.hpp>
#include <Core/Macros.hpp>
#include <Core/Result.hpp>
#include <Core/TextParsing.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

#include <array>
#include <bit>
#include <charconv>
#include <type_traits>
#include <utility>

namespace CR {

template <typename E>
struct EnumEntry
{
	StringView Name;
	E Value = {};
	bool bAlias = false;
	bool bExplicitValue = false;
};

template <typename E>
class Enum
{
public:
	using Underlying = std::underlying_type_t<E>;

	constexpr Enum(StringView type_name, const EnumEntry<E>* entries, size_t count, bool is_flags)
		: mTypeName(type_name), mpEntries(entries), mCount(count), mbFlags(is_flags)
	{
	}

	CR_FORCEINLINE constexpr StringView TypeName() const
	{
		return mTypeName;
	}

	CR_FORCEINLINE constexpr size_t Count() const
	{
		return mCount;
	}

	CR_FORCEINLINE constexpr bool IsFlags() const
	{
		return mbFlags;
	}

	CR_FORCEINLINE constexpr const EnumEntry<E>& operator[](size_t index) const
	{
		CR_ASSERT(index < mCount, "Enum entry index out of range");
		return mpEntries[index];
	}

	CR_FORCEINLINE constexpr const EnumEntry<E>* begin() const
	{
		return mpEntries;
	}

	CR_FORCEINLINE constexpr const EnumEntry<E>* end() const
	{
		return mpEntries + mCount;
	}

	constexpr const EnumEntry<E>* FindValue(E value) const
	{
		for (const EnumEntry<E>& entry : *this)
		{
			if (!entry.bAlias && entry.Value == value)
			{
				return &entry;
			}
		}

		return nullptr;
	}

	constexpr const EnumEntry<E>* FindName(StringView name) const
	{
		for (const EnumEntry<E>& entry : *this)
		{
			if (entry.Name == name)
			{
				return &entry;
			}
		}

		return nullptr;
	}

	constexpr StringView NameOf(E value) const
	{
		const EnumEntry<E>* entry = FindValue(value);

		return entry == nullptr ? StringView() : entry->Name;
	}

	constexpr Optional<E> FromName(StringView name) const
	{
		const EnumEntry<E>* entry = FindName(name);

		if (entry == nullptr)
		{
			return {};
		}

		return entry->Value;
	}

	constexpr bool Contains(E value) const
	{
		return FindValue(value) != nullptr;
	}

	constexpr bool HasDuplicateValues() const
	{
		for (size_t left = 0; left < mCount; ++left)
		{
			for (size_t right = left + 1; right < mCount; ++right)
			{
				if (!mpEntries[left].bAlias &&
				    !mpEntries[right].bAlias &&
				    mpEntries[left].Value == mpEntries[right].Value)
				{
					return true;
				}
			}
		}

		return false;
	}

	constexpr bool AllValuesExplicit() const
	{
		for (const EnumEntry<E>& entry : *this)
		{
			if (!entry.bExplicitValue)
			{
				return false;
			}
		}

		return true;
	}

	constexpr bool AllValuesSingleBit() const
	{
		for (const EnumEntry<E>& entry : *this)
		{
			const auto bits = static_cast<std::make_unsigned_t<Underlying>>(entry.Value);

			if (!entry.bAlias && bits != 0 && !std::has_single_bit(bits))
			{
				return false;
			}
		}

		return true;
	}

	String ToString(E value) const
	{
		String text;

		if (!mbFlags)
		{
			AppendValue(text, value);

			return text;
		}

		auto remaining = static_cast<std::make_unsigned_t<Underlying>>(value);

		if (remaining == 0)
		{
			AppendValue(text, value);

			return text;
		}

		for (const EnumEntry<E>& entry : *this)
		{
			const auto bits = static_cast<std::make_unsigned_t<Underlying>>(entry.Value);

			if (entry.bAlias || bits == 0 || (remaining & bits) != bits)
			{
				continue;
			}

			AppendTerm(text, entry.Name);
			remaining &= ~bits;
		}

		if (remaining != 0)
		{
			AppendHex(text, remaining);
		}

		return text;
	}

	Result<E, Error> FromString(StringView text) const
	{
		if (!mbFlags)
		{
			return ParseTerm(text.Trimmed());
		}

		using Unsigned = std::make_unsigned_t<Underlying>;

		Unsigned bits = 0;
		text = text.Trimmed();

		while (!text.IsEmpty())
		{
			const size_t bar = text.Find("|");
			const StringView term = (bar == kInvalidIndex ? text : text.Substring(0, bar)).Trimmed();
			Result<E, Error> parsed = ParseTerm(term);

			if (!parsed.has_value())
			{
				return parsed;
			}

			bits |= static_cast<Unsigned>(*parsed);
			text = bar == kInvalidIndex ? StringView() : text.Substring(bar + 1);
		}

		return static_cast<E>(bits);
	}

private:
	static void AppendTerm(String& text, StringView term)
	{
		if (!text.IsEmpty())
		{
			text.PushBack('|');
		}

		text.Append(term);
	}

	void AppendValue(String& text, E value) const
	{
		const StringView name = NameOf(value);

		if (!name.IsEmpty())
		{
			text.Append(name);

			return;
		}

		char buffer[32];
		const auto result = std::to_chars(buffer, buffer + sizeof(buffer), static_cast<Underlying>(value));

		text.Append(StringView(buffer, static_cast<size_t>(result.ptr - buffer)));
	}

	template <typename Unsigned>
	static void AppendHex(String& text, Unsigned bits)
	{
		char buffer[32] = {'0', 'x'};
		const auto result = std::to_chars(buffer + 2, buffer + sizeof(buffer), bits, 16);

		AppendTerm(text, StringView(buffer, static_cast<size_t>(result.ptr - buffer)));
	}

	Result<E, Error> ParseTerm(StringView term) const
	{
		if (term.IsEmpty())
		{
			return Error(MakeMessage("Empty value for ", term));
		}

		if (const EnumEntry<E>* entry = FindName(term))
		{
			return entry->Value;
		}

		Optional<Underlying> number = ParseNumber(term);

		if (!number.HasValue())
		{
			return Error(MakeMessage("Unknown name for ", term));
		}

		return static_cast<E>(*number);
	}

	static Optional<Underlying> ParseNumber(StringView term)
	{
		using Wide = std::conditional_t<std::is_signed_v<Underlying>, int64, uint64>;

		Wide wide = 0;

		if (!ParseIntegerText(term, wide) || static_cast<Wide>(static_cast<Underlying>(wide)) != wide)
		{
			return {};
		}

		return static_cast<Underlying>(wide);
	}

	String MakeMessage(StringView prefix, StringView term) const
	{
		String message(prefix);

		message.Append(mTypeName);
		message.Append(": '");
		message.Append(term);
		message.Append("'");

		return message;
	}

	StringView mTypeName;
	const EnumEntry<E>* mpEntries = nullptr;
	size_t mCount = 0;
	bool mbFlags = false;
};

template <typename E>
struct EnumTag
{
};

template <typename E>
concept IsDeclaredEnum = std::is_enum_v<E> && requires { EnumLookup(EnumTag<E>()); };

template <IsDeclaredEnum E>
CR_FORCEINLINE constexpr const Enum<E>& GetEnum()
{
	return EnumLookup(EnumTag<E>());
}

template <typename E>
concept IsDeclaredFlags = IsDeclaredEnum<E> && GetEnum<E>().IsFlags();

template <IsDeclaredFlags E>
CR_FORCEINLINE constexpr bool HasAllFlags(E value, E flags)
{
	return (value & flags) == flags;
}

template <IsDeclaredFlags E>
CR_FORCEINLINE constexpr bool HasAnyFlag(E value, E flags)
{
	return std::to_underlying(value & flags) != 0;
}

struct EnumValueEater
{
	uint64 Value = 0;

	template <typename T>
	constexpr EnumValueEater(T value) : Value(static_cast<uint64>(value))
	{
	}

	template <typename T>
	constexpr EnumValueEater operator=(T)
	{
		return *this;
	}

	constexpr operator uint64() const
	{
		return Value;
	}
};

template <typename E, size_t N>
struct EnumEntryTable
{
	std::array<EnumEntry<E>, N> Entries = {};
	bool bCountMatches = false;
};

constexpr bool IsEnumNameCharacter(char character)
{
	return (character >= 'a' && character <= 'z') ||
	       (character >= 'A' && character <= 'Z') ||
	       (character >= '0' && character <= '9') ||
	       character == '_';
}

template <typename E>
constexpr EnumEntry<E> ParseEnumEntry(StringView text, E value)
{
	constexpr StringView kAliasPrefix = "CR_ALIAS(";

	EnumEntry<E> entry;
	size_t position = 0;

	while (position < text.Size() && !IsEnumNameCharacter(text[position]))
	{
		++position;
	}

	entry.bAlias = text.Substring(position).Size() >= kAliasPrefix.Size() &&
	               text.Substring(position, kAliasPrefix.Size()) == kAliasPrefix;

	if (entry.bAlias)
	{
		position += kAliasPrefix.Size();
	}

	const size_t name_start = position;

	while (position < text.Size() && IsEnumNameCharacter(text[position]))
	{
		++position;
	}

	entry.Name = text.Substring(name_start, position - name_start);
	entry.Value = value;
	entry.bExplicitValue = text.Find("=") != kInvalidIndex;

	return entry;
}

template <typename E, size_t N>
constexpr EnumEntryTable<E, N> ParseEnumEntries(const char* text, const uint64 (&values)[N])
{
	using Underlying = std::underlying_type_t<E>;

	EnumEntryTable<E, N> table;
	const StringView whole(text);
	size_t count = 0;
	size_t depth = 0;
	size_t start = 0;

	for (size_t index = 0; index <= whole.Size(); ++index)
	{
		const char character = index < whole.Size() ? whole[index] : ',';

		if (character == '(' || character == '{' || character == '[')
		{
			++depth;
		}
		else if (character == ')' || character == '}' || character == ']')
		{
			--depth;
		}
		else if (character == ',' && depth == 0)
		{
			if (count < N)
			{
				const E value = static_cast<E>(static_cast<Underlying>(values[count]));
				table.Entries[count] = ParseEnumEntry<E>(whole.Substring(start, index - start), value);
			}

			++count;
			start = index + 1;
		}
	}

	table.bCountMatches = count == N;

	return table;
}

} // namespace CR

#define CR_ALIAS(name) name

#define CR_DETAIL_ENUM_RAW_VALUE(entry) ((::CR::EnumValueEater)entry).Value,

#define CR_DETAIL_ENUM_FLAG_OPERATORS(name)                                             \
	[[nodiscard]] constexpr name operator|(name left, name right)                       \
	{                                                                                   \
		return static_cast<name>(std::to_underlying(left) | std::to_underlying(right)); \
	}                                                                                   \
	[[nodiscard]] constexpr name operator&(name left, name right)                       \
	{                                                                                   \
		return static_cast<name>(std::to_underlying(left) & std::to_underlying(right)); \
	}                                                                                   \
	[[nodiscard]] constexpr name operator^(name left, name right)                       \
	{                                                                                   \
		return static_cast<name>(std::to_underlying(left) ^ std::to_underlying(right)); \
	}                                                                                   \
	[[nodiscard]] constexpr name operator~(name value)                                  \
	{                                                                                   \
		return static_cast<name>(~std::to_underlying(value));                           \
	}                                                                                   \
	constexpr name& operator|=(name& left, name right)                                  \
	{                                                                                   \
		return left = left | right;                                                     \
	}                                                                                   \
	constexpr name& operator&=(name& left, name right)                                  \
	{                                                                                   \
		return left = left & right;                                                     \
	}                                                                                   \
	constexpr name& operator^=(name& left, name right)                                  \
	{                                                                                   \
		return left = left ^ right;                                                     \
	}

#define CR_DETAIL_ENUM_FLAG_OPERATORS_false(name)
#define CR_DETAIL_ENUM_FLAG_OPERATORS_true(name) CR_DETAIL_ENUM_FLAG_OPERATORS(name)

#define CR_DETAIL_DECLARE_ENUM(name, underlying, is_flags, text, ...)                                               \
	enum class name : underlying                                                                                    \
	{                                                                                                               \
		__VA_ARGS__                                                                                                 \
	};                                                                                                              \
	struct name##EnumValues                                                                                         \
	{                                                                                                               \
		enum CRRaw : underlying                                                                                     \
		{                                                                                                           \
			__VA_ARGS__                                                                                             \
		};                                                                                                          \
		static constexpr ::CR::uint64 kRaw[] = {CR_FOR_EACH(CR_DETAIL_ENUM_RAW_VALUE, __VA_ARGS__)};                \
	};                                                                                                              \
	inline constexpr char name##EnumText[] = text;                                                                  \
	inline constexpr auto name##EnumEntries = ::CR::ParseEnumEntries<name>(name##EnumText, name##EnumValues::kRaw); \
	inline constexpr ::CR::Enum<name> name##Enum(                                                                   \
		#name,                                                                                                      \
		name##EnumEntries.Entries.data(),                                                                           \
		name##EnumEntries.Entries.size(),                                                                           \
		is_flags);                                                                                                  \
	[[nodiscard]] constexpr const ::CR::Enum<name>& EnumLookup(::CR::EnumTag<name>)                                 \
	{                                                                                                               \
		return name##Enum;                                                                                          \
	}                                                                                                               \
	static_assert(name##EnumEntries.bCountMatches, #name " has an entry the declaration could not split");          \
	static_assert(!name##Enum.HasDuplicateValues(), #name " has two entries with one value, mark one CR_ALIAS");    \
	static_assert(!(is_flags) || name##Enum.AllValuesExplicit(), #name " flags need an explicit value each");       \
	static_assert(!(is_flags) || name##Enum.AllValuesSingleBit(), #name " flags need one bit per value");           \
	CR_DETAIL_ENUM_FLAG_OPERATORS_##is_flags(name)

#define CR_DECLARE_ENUM(name, ...) CR_DETAIL_DECLARE_ENUM(name, ::CR::uint32, false, #__VA_ARGS__, __VA_ARGS__)

#define CR_DECLARE_ENUM_TYPED(name, underlying, ...) \
	CR_DETAIL_DECLARE_ENUM(name, underlying, false, #__VA_ARGS__, __VA_ARGS__)

#define CR_DECLARE_FLAGS(name, ...) CR_DETAIL_DECLARE_ENUM(name, ::CR::uint32, true, #__VA_ARGS__, __VA_ARGS__)

#define CR_DECLARE_FLAGS_TYPED(name, underlying, ...) \
	CR_DETAIL_DECLARE_ENUM(name, underlying, true, #__VA_ARGS__, __VA_ARGS__)
