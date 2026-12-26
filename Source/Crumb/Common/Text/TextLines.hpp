// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

namespace CR {

class LineInterner;

class TextLines
{
public:
	TextLines(StringView text, LineInterner& interner, bool ignore_carriage_returns);

	size_t GetCount() const
	{
		return mIds.Size();
	}

	Span<const uint32> GetIds() const
	{
		return Span<const uint32>(mIds.Data(), mIds.Size());
	}

	StringView GetLine(size_t index) const;

	StringView GetRange(size_t start, size_t end) const
	{
		return mText.Substring(mStarts[start], mStarts[end] - mStarts[start]);
	}

	StringView GetContent(size_t index) const;

	bool HasNewline(size_t index) const;

private:
	StringView mText;
	Array<size_t> mStarts;
	Array<uint32> mIds;
	bool mbIgnoreCarriageReturns = false;
};

} // namespace CR
