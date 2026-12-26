// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/LineInterner.hpp>

#include <Core/Hash.hpp>
#include <Core/Memory/Memory.hpp>

namespace CR {

namespace {

constexpr uint32 kEmptySlot = 0;
constexpr size_t kInitialSlotCount = 1024;

uint64 HashLine(StringView content, bool has_newline)
{
	uint64 hash = kHashSeed ^ (content.Size() * 0x9E3779B97F4A7C15ull) ^ (has_newline ? 1 : 0);
	const char* bytes = content.Data();
	size_t remaining = content.Size();

	while (remaining >= sizeof(uint64))
	{
		uint64 word = 0;
		Memory::Copy(static_cast<void*>(&word), static_cast<const void*>(bytes), sizeof(word));
		hash = (hash ^ word) * 0xFF51AFD7ED558CCDull;
		hash ^= hash >> 32;
		bytes += sizeof(uint64);
		remaining -= sizeof(uint64);
	}

	uint64 tail = 0;

	if (remaining != 0)
	{
		Memory::Copy(static_cast<void*>(&tail), static_cast<const void*>(bytes), remaining);
	}

	return MixHash(hash ^ tail);
}

} // namespace

void LineInterner::Reserve(size_t expected_lines)
{
	if (expected_lines == 0)
	{
		return;
	}

	mEntries.Reserve(expected_lines);
	const size_t wanted_slots = expected_lines <= (~size_t(0) / 2) ? expected_lines * 2 : expected_lines;
	size_t slot_count = kInitialSlotCount;

	while (slot_count < wanted_slots && slot_count <= (~size_t(0) / 2))
	{
		slot_count *= 2;
	}

	if (slot_count > mSlots.Size())
	{
		GrowTo(slot_count);
	}
}

uint32 LineInterner::Intern(StringView content, bool has_newline)
{
	if ((mEntries.Size() + 1) * 2 > mSlots.Size())
	{
		Grow();
	}

	const uint64 hash = HashLine(content, has_newline);
	const size_t mask = mSlots.Size() - 1;
	size_t slot = static_cast<size_t>(hash) & mask;

	while (mSlots[slot] != kEmptySlot)
	{
		const uint32 id = mSlots[slot] - 1;
		const Entry& entry = mEntries[id];

		if (entry.Hash == hash && entry.Size == content.Size() && entry.bHasNewline == has_newline && Memory::Compare(entry.pData, content.Data(), content.Size()) == 0)
		{
			return id;
		}

		slot = (slot + 1) & mask;
	}

	const uint32 id = static_cast<uint32>(mEntries.Size());
	mEntries.PushBack(Entry{hash, content.Data(), content.Size(), has_newline});
	mSlots[slot] = id + 1;

	return id;
}

void LineInterner::Grow()
{
	GrowTo(mSlots.IsEmpty() ? kInitialSlotCount : mSlots.Size() * 2);
}

void LineInterner::GrowTo(size_t slot_count)
{
	mSlots.Clear();
	mSlots.Resize(slot_count, kEmptySlot);

	const size_t mask = slot_count - 1;

	for (size_t id = 0; id < mEntries.Size(); ++id)
	{
		size_t slot = static_cast<size_t>(mEntries[id].Hash) & mask;

		while (mSlots[slot] != kEmptySlot)
		{
			slot = (slot + 1) & mask;
		}

		mSlots[slot] = static_cast<uint32>(id + 1);
	}
}

} // namespace CR
