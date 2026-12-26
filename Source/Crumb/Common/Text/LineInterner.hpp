// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

namespace CR {

class LineInterner
{
public:
	void Reserve(size_t expected_lines);
	uint32 Intern(StringView content, bool has_newline);

	size_t GetCount() const
	{
		return mEntries.Size();
	}

private:
	struct Entry
	{
		uint64 Hash = 0;
		const char* pData = nullptr;
		size_t Size = 0;
		bool bHasNewline = false;
	};

	void Grow();
	void GrowTo(size_t slot_count);

	Array<Entry> mEntries;
	Array<uint32> mSlots;
};

} // namespace CR
