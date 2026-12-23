// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/FileType.hpp>

#include <Core/Characters.hpp>
#include <Core/Format.hpp>

#include <charconv>

namespace CR {

namespace {

constexpr StringView kKeepHeadName = "KeepHead";

size_t FindTermEnd(StringView text, size_t start)
{
	for (size_t index = start; index < text.Size(); ++index)
	{
		if (text[index] == '+' || text[index] == '-')
		{
			return index;
		}
	}

	return text.Size();
}

template <typename E>
const EnumEntry<E>* FindNameIgnoringCase(StringView name)
{
	for (const EnumEntry<E>& entry : GetEnum<E>())
	{
		if (!entry.bAlias && EqualsIgnoreAsciiCase(entry.Name, name))
		{
			return &entry;
		}
	}

	return nullptr;
}

Result<uint32> ParseKeepHead(StringView whole, StringView value)
{
	uint32 count = 0;
	bool digits_only = !value.IsEmpty();

	for (const char character : value)
	{
		digits_only = digits_only && character >= '0' && character <= '9';
	}

	const auto result = std::from_chars(value.Data(), value.Data() + value.Size(), count, 10);

	if (!digits_only ||
	    result.ec != std::errc() ||
	    result.ptr != value.Data() + value.Size() ||
	    count == 0 ||
	    count > kMaxKeepHead)
	{
		return CR_MAKE_ERROR("The file type '{}' needs KeepHead to be a count from 1 to {}", whole, kMaxKeepHead);
	}

	return count;
}

} // namespace

FileType FileType::Default(EFileTypeBase base)
{
	FileType type;
	type.Base = base;
	type.Flags = base == EFileTypeBase::Binary ? EFileTypeFlags::Exclusive : EFileTypeFlags::None;

	return type;
}

Result<FileType> FileType::Parse(StringView text)
{
	const size_t base_end = FindTermEnd(text, 0);
	const StringView base_name = text.Substring(0, base_end).Trimmed();
	const EnumEntry<EFileTypeBase>* base = FindNameIgnoringCase<EFileTypeBase>(base_name);

	if (base == nullptr)
	{
		return CR_MAKE_ERROR("The file type '{}' doesn't start with Text or Binary", text);
	}

	FileType type = Default(base->Value);
	EFileTypeFlags named = EFileTypeFlags::None;

	bool has_keep_head = false;
	size_t position = base_end;

	while (position < text.Size())
	{
		const bool is_removal = text[position] == '-';
		const size_t term_end = FindTermEnd(text, position + 1);
		const StringView term = text.Substring(position + 1, term_end - position - 1).Trimmed();
		position = term_end;

		const size_t equals = term.Find('=');
		const StringView name = (equals == kInvalidIndex ? term : term.Substring(0, equals)).Trimmed();

		if (EqualsIgnoreAsciiCase(name, kKeepHeadName))
		{
			if (is_removal || has_keep_head || equals == kInvalidIndex)
			{
				return CR_MAKE_ERROR("The file type '{}' must name KeepHead once, as +KeepHead=N", text);
			}

			CR_TRY_ASSIGN(type.KeepHead, ParseKeepHead(text, term.Substring(equals + 1).Trimmed()));
			has_keep_head = true;
			continue;
		}

		const EnumEntry<EFileTypeFlags>* flag = FindNameIgnoringCase<EFileTypeFlags>(name);

		if (flag == nullptr || flag->Value == EFileTypeFlags::None || equals != kInvalidIndex)
		{
			return CR_MAKE_ERROR(
				"The file type '{}' has '{}', which isn't Exclusive, Executable, Writable or KeepHead=N",
				text,
				term);
		}

		if (HasAnyFlag(named, flag->Value))
		{
			return CR_MAKE_ERROR("The file type '{}' names {} twice", text, flag->Name);
		}

		named |= flag->Value;

		if (!is_removal)
		{
			type.Flags |= flag->Value;
			continue;
		}

		if (flag->Value != EFileTypeFlags::Exclusive || type.Base != EFileTypeBase::Binary)
		{
			return CR_MAKE_ERROR(
				"The file type '{}' removes {}, and only Binary's default Exclusive can be removed",
				text,
				flag->Name);
		}

		type.Flags &= ~flag->Value;
	}

	return type;
}

String FileType::ToString() const
{
	String text(GetEnum<EFileTypeBase>().NameOf(Base));
	const FileType default_type = Default(Base);

	if (HasAllFlags(default_type.Flags, EFileTypeFlags::Exclusive) && !HasFlag(EFileTypeFlags::Exclusive))
	{
		text.Append("-Exclusive");
	}

	for (const EnumEntry<EFileTypeFlags>& entry : GetEnum<EFileTypeFlags>())
	{
		if (entry.bAlias || entry.Value == EFileTypeFlags::None || !HasFlag(entry.Value))
		{
			continue;
		}

		if (HasAnyFlag(default_type.Flags, entry.Value))
		{
			continue;
		}

		text.PushBack('+');
		text.Append(entry.Name);
	}

	if (KeepHead != 0)
	{
		FormatTo(text, "+{}={}", kKeepHeadName, KeepHead);
	}

	return text;
}

} // namespace CR
