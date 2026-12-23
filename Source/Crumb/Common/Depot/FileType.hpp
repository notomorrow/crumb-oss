// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <format>

namespace CR {

CR_DECLARE_ENUM_TYPED(EFileTypeBase, uint8, Text = 0, Binary = 1);

CR_DECLARE_FLAGS(EFileTypeFlags, None = 0x0, Exclusive = 0x1, Executable = 0x2, Writable = 0x4);

inline constexpr EFileTypeFlags kAllFileTypeFlags =
	EFileTypeFlags::Exclusive | EFileTypeFlags::Executable | EFileTypeFlags::Writable;

inline constexpr uint32 kMaxKeepHead = 1'000'000;

struct FileType
{
	EFileTypeBase Base = EFileTypeBase::Text;
	EFileTypeFlags Flags = EFileTypeFlags::None;
	uint32 KeepHead = 0;

	bool operator==(const FileType& other) const = default;

	static FileType Default(EFileTypeBase base);

	static Result<FileType> Parse(StringView text);

	String ToString() const;

	CR_FORCEINLINE bool HasFlag(EFileTypeFlags flag) const
	{
		return HasAllFlags(Flags, flag);
	}
};

} // namespace CR

template <>
struct std::formatter<CR::FileType, char> : std::formatter<std::string_view, char>
{
	template <typename FormatContext>
	auto format(const CR::FileType& type, FormatContext& context) const
	{
		const CR::String text = type.ToString();

		return std::formatter<std::string_view, char>::format(std::string_view(text.Data(), text.Size()), context);
	}
};
