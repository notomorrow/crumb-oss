// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <format>

namespace CR {

inline constexpr size_t kMaxDepotPathSize = 4096;
inline constexpr size_t kMaxPathSegmentSize = 255;

Result<> ValidatePathSegment(StringView segment);
Result<> ValidateStreamPath(StringView path);

String FoldPathCase(StringView path);

class DepotPath
{
public:
	DepotPath() = default;

	static Result<DepotPath> Parse(StringView text);

	static Result<DepotPath> FromParts(StringView stream_root, StringView stream_path);

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mText.IsEmpty();
	}

	CR_FORCEINLINE StringView View() const
	{
		return mText.View();
	}

	StringView Depot() const;
	StringView Stream() const;

	StringView StreamRoot() const;
	StringView StreamPath() const;

	StringView FileName() const;

	CR_FORCEINLINE StringView Folded() const
	{
		return mFolded.View();
	}

	StringView FoldedStreamPath() const;

	CR_FORCEINLINE bool IsSameFile(const DepotPath& other) const
	{
		return mFolded.View() == other.mFolded.View();
	}

	CR_FORCEINLINE bool IsCaseOnlyRename(const DepotPath& other) const
	{
		return IsSameFile(other) && mText.View() != other.mText.View();
	}

	CR_FORCEINLINE bool operator==(const DepotPath& other) const
	{
		return mText.View() == other.mText.View();
	}

private:
	String mText;
	String mFolded;

	uint32 mStreamStart = 0;
	uint32 mPathStart = 0;
	uint32 mFoldedPathStart = 0;
};

} // namespace CR

template <>
struct std::formatter<CR::DepotPath, char> : std::formatter<CR::StringView, char>
{
	template <typename FormatContext>
	auto format(const CR::DepotPath& path, FormatContext& context) const
	{
		return std::formatter<CR::StringView, char>::format(path.View(), context);
	}
};
