// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Content/ContentHasher.hpp>

#include <Core/Memory/Memory.hpp>

#include <blake3.h>

namespace CR {

namespace {

static_assert(BLAKE3_OUT_LEN == ContentHash::kSize, "A content hash holds one BLAKE3 output");

blake3_hasher* GetHasher(std::byte* state)
{
	return reinterpret_cast<blake3_hasher*>(state);
}

const blake3_hasher* GetHasher(const std::byte* state)
{
	return reinterpret_cast<const blake3_hasher*>(state);
}

} // namespace

ContentHasher::ContentHasher()
{
	static_assert(sizeof(blake3_hasher) <= kStateSize, "ContentHasher's state is too small for blake3_hasher");
	static_assert(alignof(blake3_hasher) <= 8, "ContentHasher's state is less aligned than blake3_hasher");

	Reset();
}

ContentHasher::ContentHasher(const ContentHasher& other)
{
	Memory::Copy(mState, other.mState, sizeof(blake3_hasher));
}

ContentHasher& ContentHasher::operator=(const ContentHasher& other)
{
	if (this != &other)
	{
		Memory::Copy(mState, other.mState, sizeof(blake3_hasher));
	}

	return *this;
}

void ContentHasher::Update(ConstByteView bytes)
{
	if (bytes.Size() != 0)
	{
		blake3_hasher_update(GetHasher(mState), bytes.Data(), bytes.Size());
	}
}

ContentHash ContentHasher::Finish() const
{
	ContentHash hash;
	blake3_hasher_finalize(GetHasher(mState), hash.Bytes, ContentHash::kSize);

	return hash;
}

void ContentHasher::Reset()
{
	blake3_hasher_init(GetHasher(mState));
}

ContentHash HashContent(ConstByteView bytes)
{
	ContentHasher hasher;
	hasher.Update(bytes);

	return hasher.Finish();
}

} // namespace CR
