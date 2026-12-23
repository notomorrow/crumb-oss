// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/ChunkCache.hpp>

#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>

namespace CR {

namespace {

constexpr size_t kFolderNameLength = 2;

std::filesystem::path ToFileSystemPath(StringView text)
{
	return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.Data()), text.Size()));
}

int64 GetNowWriteTime()
{
	return static_cast<int64>(std::filesystem::file_time_type::clock::now().time_since_epoch().count());
}

Result<> WriteChunkFile(StringView path, ConstByteView bytes)
{
	const String temp_path = Format("{}.{}.tmp", path, UUID().ToString());
	File file;
	CR_TRY(file.Open(temp_path.View(), File::EModType::Write, File::EDataType::Binary));
	Result<> written = file.WriteRaw(bytes.Data(), bytes.Size());
	Result<> closed = file.Close();

	if (written && !closed)
	{
		written = closed;
	}

	std::error_code error;

	if (written)
	{
		std::filesystem::rename(ToFileSystemPath(temp_path.View()), ToFileSystemPath(path), error);
	}

	if (!written || error)
	{
		(void)RemoveFile(temp_path.View());

		return written ? CR_MAKE_ERROR("Can't move a chunk into the cache at {}", path) : written;
	}

	return {};
}

struct FoundChunk
{
	ContentHash Hash;
	uint64 Size = 0;
	int64 WriteTime = 0;
};

} // namespace

Result<> ChunkCache::Open(StringView folder, uint64 max_size)
{
	mFolder = folder;
	CR_TRY(CreateFolders(mFolder.View()));

	Array<ListedFile> files;
	(void)ListFiles(mFolder.View(), {}, files);
	Array<FoundChunk> found;
	Array<String> strays;

	for (const ListedFile& file : files)
	{
		const StringView path = file.Path.View();
		const StringView name = FileNameOf(path);
		const Optional<ContentHash> hash = ContentHash::TryParse(name);

		if (!hash.HasValue() ||
		    path.Size() != kFolderNameLength + 1 + ContentHash::kTextLength ||
		    path.Substring(0, kFolderNameLength) != name.Substring(0, kFolderNameLength) ||
		    hash->ToString().View() != name)
		{
			strays.PushBack(JoinPath(mFolder.View(), path));
			continue;
		}

		found.PushBack(FoundChunk{*hash, file.Size, file.WriteTime});
	}

	for (const String& stray : strays)
	{
		(void)RemoveFile(stray.View());
	}

	std::sort(found.Data(), found.Data() + found.Size(), [](const FoundChunk& left, const FoundChunk& right) {
		return left.WriteTime < right.WriteTime;
	});

	Array<ContentHash> evicted;

	{
		UniqueLock lock(mLock);
		mIndex.Clear();
		mNodes.Clear();
		mFreeNodes.Clear();
		mHead = kNoNode;
		mTail = kNoNode;
		mTotalSize = 0;
		mMaxSize = max_size;

		for (const FoundChunk& chunk : found)
		{
			InsertLocked(chunk.Hash, chunk.Size);
		}

		CollectEvictionsLocked(evicted);
	}

	DeleteFiles(Span<const ContentHash>(evicted.Data(), evicted.Size()));

	return {};
}

Result<Optional<ByteBuffer>> ChunkCache::Get(const ContentHash& hash)
{
	if (!Contains(hash))
	{
		return Optional<ByteBuffer>();
	}

	const String path = GetChunkPath(hash);
	Result<ByteBuffer> bytes = ReadFileBytes(path.View());

	if (!bytes || HashContent(bytes->ToByteView()) != hash)
	{
		if (bytes)
		{
			(void)RemoveFile(path.View());
		}

		UniqueLock lock(mLock);
		RemoveLocked(hash);

		return Optional<ByteBuffer>();
	}

	{
		UniqueLock lock(mLock);
		const auto found = mIndex.Find(hash);

		if (found != mIndex.end())
		{
			Unlink(found->Value);
			LinkFront(found->Value);
		}
	}

	(void)SetWriteTime(path.View(), GetNowWriteTime());

	return Optional<ByteBuffer>(std::move(*bytes));
}

Result<> ChunkCache::Put(const ContentHash& hash, ConstByteView bytes)
{
	{
		UniqueLock lock(mLock);

		if (bytes.Size() > mMaxSize)
		{
			return {};
		}
	}

	if (Contains(hash) && FileExists(GetChunkPath(hash).View()))
	{
		UniqueLock lock(mLock);
		const auto found = mIndex.Find(hash);

		if (found != mIndex.end())
		{
			Unlink(found->Value);
			LinkFront(found->Value);
		}

		return {};
	}

	const String path = GetChunkPath(hash);

	if (!WriteChunkFile(path.View(), bytes))
	{
		CR_TRY(CreateFolders(FolderOf(path.View())));
		CR_TRY(WriteChunkFile(path.View(), bytes));
	}

	Array<ContentHash> evicted;

	{
		UniqueLock lock(mLock);
		RemoveLocked(hash);
		InsertLocked(hash, bytes.Size());
		CollectEvictionsLocked(evicted);
	}

	DeleteFiles(Span<const ContentHash>(evicted.Data(), evicted.Size()));

	return {};
}

bool ChunkCache::Contains(const ContentHash& hash) const
{
	UniqueLock lock(mLock);

	return mIndex.Find(hash) != mIndex.end();
}

Result<> ChunkCache::SetMaxSize(uint64 max_size)
{
	Array<ContentHash> evicted;

	{
		UniqueLock lock(mLock);
		mMaxSize = max_size;
		CollectEvictionsLocked(evicted);
	}

	DeleteFiles(Span<const ContentHash>(evicted.Data(), evicted.Size()));

	return {};
}

Result<> ChunkCache::Clear()
{
	{
		UniqueLock lock(mLock);
		mIndex.Clear();
		mNodes.Clear();
		mFreeNodes.Clear();
		mHead = kNoNode;
		mTail = kNoNode;
		mTotalSize = 0;
	}

	CR_TRY(RemoveFolder(mFolder.View()));

	return CreateFolders(mFolder.View());
}

uint64 ChunkCache::GetTotalSize() const
{
	UniqueLock lock(mLock);

	return mTotalSize;
}

size_t ChunkCache::GetCount() const
{
	UniqueLock lock(mLock);

	return mIndex.Size();
}

String ChunkCache::GetChunkPath(const ContentHash& hash) const
{
	char text[ContentHash::kTextLength];
	hash.WriteText(text);
	const StringView name(text, sizeof(text));

	return Format("{}/{}/{}", mFolder, name.Substring(0, kFolderNameLength), name);
}

void ChunkCache::LinkFront(uint32 index)
{
	Node& node = mNodes[index];
	node.Prev = kNoNode;
	node.Next = mHead;

	if (mHead != kNoNode)
	{
		mNodes[mHead].Prev = index;
	}

	mHead = index;

	if (mTail == kNoNode)
	{
		mTail = index;
	}
}

void ChunkCache::Unlink(uint32 index)
{
	Node& node = mNodes[index];

	if (node.Prev != kNoNode)
	{
		mNodes[node.Prev].Next = node.Next;
	}
	else
	{
		mHead = node.Next;
	}

	if (node.Next != kNoNode)
	{
		mNodes[node.Next].Prev = node.Prev;
	}
	else
	{
		mTail = node.Prev;
	}

	node.Prev = kNoNode;
	node.Next = kNoNode;
}

void ChunkCache::InsertLocked(const ContentHash& hash, uint64 size)
{
	uint32 index = 0;

	if (!mFreeNodes.IsEmpty())
	{
		index = mFreeNodes.Back();
		mFreeNodes.PopBack();
	}
	else
	{
		index = static_cast<uint32>(mNodes.Size());
		mNodes.EmplaceBack();
	}

	mNodes[index].Hash = hash;
	mNodes[index].Size = size;
	LinkFront(index);
	mIndex.Set(hash, index);
	mTotalSize += size;
}

void ChunkCache::RemoveLocked(const ContentHash& hash)
{
	const auto found = mIndex.Find(hash);

	if (found == mIndex.end())
	{
		return;
	}

	const uint32 index = found->Value;
	mIndex.Erase(hash);
	Unlink(index);
	mTotalSize -= mNodes[index].Size;
	mFreeNodes.PushBack(index);
}

void ChunkCache::CollectEvictionsLocked(Array<ContentHash>& out_evicted)
{
	while (mTotalSize > mMaxSize && mTail != kNoNode)
	{
		const ContentHash hash = mNodes[mTail].Hash;
		RemoveLocked(hash);
		out_evicted.PushBack(hash);
	}
}

void ChunkCache::DeleteFiles(Span<const ContentHash> hashes) const
{
	for (const ContentHash& hash : hashes)
	{
		(void)RemoveFile(GetChunkPath(hash).View());
	}
}

} // namespace CR
