// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>

#include <atomic>

namespace CR {

class ChunkCache
{
public:
	ChunkCache() = default;
	~ChunkCache();
	ChunkCache(const ChunkCache&) = delete;
	ChunkCache& operator=(const ChunkCache&) = delete;

	Result<> Open(StringView folder, uint64 max_size);

	void Close();

	Result<Optional<ByteBuffer>> Get(const ContentHash& hash);

	Result<> Put(const ContentHash& hash, ConstByteView bytes);

	bool Contains(const ContentHash& hash) const;

	Result<> SetMaxSize(uint64 max_size);

	Result<> Clear();

	uint64 GetTotalSize() const;
	size_t GetCount() const;

	CR_FORCEINLINE uint64 GetMaxSize() const
	{
		return mMaxSize;
	}

	String GetChunkPath(const ContentHash& hash) const;

private:
	static constexpr uint32 kNoNode = ~uint32(0);

	struct Node
	{
		ContentHash Hash;
		uint64 Size = 0;
		uint32 Prev = kNoNode;
		uint32 Next = kNoNode;
	};

	void LinkFront(uint32 index);
	void Unlink(uint32 index);
	void InsertLocked(const ContentHash& hash, uint64 size);
	void RemoveLocked(const ContentHash& hash);
	void CollectEvictionsLocked(Array<ContentHash>& out_evicted);
	void DeleteFiles(Span<const ContentHash> hashes) const;
	void SaveIndex();

	String mFolder;
	uint64 mMaxSize = 0;

	mutable SpinLock mLock;

	HashMap<ContentHash, uint32> mIndex;
	Array<Node> mNodes;
	Array<uint32> mFreeNodes;
	uint32 mHead = kNoNode;
	uint32 mTail = kNoNode;
	uint64 mTotalSize = 0;
	bool mbDirty = false;
	std::atomic<uint8> mCreatedShards[256]{};
};

} // namespace CR
