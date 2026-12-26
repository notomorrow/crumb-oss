// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/ChunkCache.hpp>

#include <Core/Format.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr size_t kFolderNameLength = 2;
constexpr StringView kIndexFileName = "Index.bin";
constexpr uint8 kIndexMagic[4] = {'C', 'R', 'C', 'I'};
constexpr uint32 kIndexVersion = 1;
constexpr size_t kIndexHeaderSize = 16;
constexpr size_t kIndexEntrySize = ContentHash::kSize + sizeof(uint64);
constexpr size_t kIndexFooterSize = ContentHash::kSize;
constexpr uint32 kMaxIndexEntries = 4'000'000;

int32 ParseHexDigit(char c)
{
	if (c >= '0' && c <= '9')
	{
		return c - '0';
	}

	if (c >= 'a' && c <= 'f')
	{
		return 10 + (c - 'a');
	}

	return -1;
}

Result<> WriteChunkFile(StringView path, ConstByteView bytes)
{
	const String temp_path = Format("{}.{}.tmp", path, UUID().ToString());
	Result<> written = WriteFileBytes(temp_path.View(), bytes);

	if (!written.has_value())
	{
		(void)RemoveFile(temp_path.View());

		return written;
	}

	Result<> renamed = RenameFile(temp_path.View(), path, false);

	if (!renamed.has_value())
	{
		(void)RemoveFile(temp_path.View());

		return CR_MAKE_ERROR("Can't move a chunk into the cache at {}", path);
	}

	return {};
}

struct FoundChunk
{
	ContentHash Hash;
	uint64 Size = 0;
	int64 WriteTime = 0;
};

struct IndexedChunk
{
	ContentHash Hash;
	uint64 Size = 0;
};

bool LoadIndexFile(StringView path, Array<IndexedChunk>& out_entries)
{
	Result<ByteBuffer> bytes = ReadFileBytes(path);

	if (!bytes.has_value() || bytes->Size() < kIndexHeaderSize + kIndexFooterSize)
	{
		return false;
	}

	const size_t body_size = bytes->Size() - kIndexFooterSize;
	const ContentHash actual_checksum = HashContent(bytes->ToByteView(0, body_size));
	ContentHash expected_checksum;
	Memory::Copy<void>(expected_checksum.Bytes, bytes->Data() + body_size, ContentHash::kSize);

	if (actual_checksum != expected_checksum)
	{
		return false;
	}

	MemoryByteReader reader(bytes->ToByteView(0, body_size));
	uint8 magic[4] = {};
	uint32 version = 0;
	uint32 count = 0;
	uint32 reserved = 0;

	if (!reader.Read(magic, sizeof(magic)) || !reader.Read(version) || !reader.Read(count) || !reader.Read(reserved))
	{
		return false;
	}

	if (Memory::Compare(magic, kIndexMagic, sizeof(kIndexMagic)) != 0 || version != kIndexVersion || reserved != 0 || count > kMaxIndexEntries)
	{
		return false;
	}

	if (body_size != kIndexHeaderSize + static_cast<size_t>(count) * kIndexEntrySize)
	{
		return false;
	}

	out_entries.Clear();
	out_entries.Reserve(count);

	for (uint32 index = 0; index < count; ++index)
	{
		IndexedChunk& entry = out_entries.EmplaceBack();

		if (!reader.Read(entry.Hash.Bytes, ContentHash::kSize) || !reader.Read(entry.Size))
		{
			out_entries.Clear();

			return false;
		}
	}

	return true;
}

} // namespace

ChunkCache::~ChunkCache()
{
	Close();
}

void ChunkCache::Close()
{
	SaveIndex();
}

void ChunkCache::SaveIndex()
{
	if (mFolder.IsEmpty())
	{
		return;
	}

	Array<IndexedChunk> snapshot;

	{
		UniqueLock lock(mLock);

		if (!mbDirty)
		{
			return;
		}

		snapshot.Reserve(mIndex.Size());

		for (uint32 index = mTail; index != kNoNode; index = mNodes[index].Prev)
		{
			snapshot.PushBack(IndexedChunk{mNodes[index].Hash, mNodes[index].Size});
		}

		mbDirty = false;
	}

	if (!FolderExists(mFolder.View()))
	{
		return;
	}

	ByteWriter writer;
	writer.Reserve(kIndexHeaderSize + snapshot.Size() * kIndexEntrySize + kIndexFooterSize);
	writer.Write(kIndexMagic, sizeof(kIndexMagic));
	writer.Write(kIndexVersion);
	writer.Write(static_cast<uint32>(snapshot.Size()));
	writer.Write(uint32(0));

	for (const IndexedChunk& entry : snapshot)
	{
		writer.Write(entry.Hash.Bytes, ContentHash::kSize);
		writer.Write(entry.Size);
	}

	const ContentHash checksum = HashContent(writer.View());
	writer.Write(checksum.Bytes, ContentHash::kSize);

	const String index_path = JoinPath(mFolder.View(), kIndexFileName);
	(void)WriteChunkFile(index_path.View(), writer.View());
}

Result<> ChunkCache::Open(StringView folder, uint64 max_size)
{
	mFolder = folder;
	CR_TRY(CreateFolders(mFolder.View()));

	for (std::atomic<uint8>& shard : mCreatedShards)
	{
		shard.store(0, std::memory_order_relaxed);
	}

	Array<FolderEntry> top_entries;
	(void)ListFolder(mFolder.View(), top_entries);

	for (const FolderEntry& entry : top_entries)
	{
		if (entry.Kind == EFolderEntry::File)
		{
			if (entry.Name.View() != kIndexFileName)
			{
				(void)RemoveFile(JoinPath(mFolder.View(), entry.Name.View()).View());
			}
		}
		else if (entry.Kind == EFolderEntry::Folder && entry.Name.Size() == kFolderNameLength)
		{
			const int32 hi = ParseHexDigit(entry.Name[0]);
			const int32 lo = ParseHexDigit(entry.Name[1]);

			if (hi >= 0 && lo >= 0)
			{
				mCreatedShards[(hi << 4) | lo].store(1, std::memory_order_relaxed);
			}
		}
	}

	const String index_path = JoinPath(mFolder.View(), kIndexFileName);
	Array<IndexedChunk> indexed;
	const bool loaded_index = LoadIndexFile(index_path.View(), indexed);

	if (!loaded_index)
	{
		Array<ListedFile> files;
		(void)ListFiles(mFolder.View(), {}, files);
		Array<FoundChunk> found;
		Array<String> strays;

		for (const ListedFile& file : files)
		{
			const StringView path = file.Path.View();

			if (path == kIndexFileName)
			{
				continue;
			}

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

		indexed.Reserve(found.Size());

		for (const FoundChunk& chunk : found)
		{
			indexed.PushBack(IndexedChunk{chunk.Hash, chunk.Size});
		}
	}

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

		for (const IndexedChunk& chunk : indexed)
		{
			InsertLocked(chunk.Hash, chunk.Size);
		}

		CollectEvictionsLocked(evicted);
		mbDirty = !loaded_index || !evicted.IsEmpty();
	}

	DeleteFiles(Span<const ContentHash>(evicted.Data(), evicted.Size()));
	SaveIndex();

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
		mbDirty = true;

		return Optional<ByteBuffer>();
	}

	{
		UniqueLock lock(mLock);
		const auto found = mIndex.Find(hash);

		if (found != mIndex.end() && found->Value != mHead)
		{
			Unlink(found->Value);
			LinkFront(found->Value);
			mbDirty = true;
		}
	}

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

		if (found != mIndex.end() && found->Value != mHead)
		{
			Unlink(found->Value);
			LinkFront(found->Value);
			mbDirty = true;
		}

		return {};
	}

	const String path = GetChunkPath(hash);
	const uint8 shard = hash.Bytes[0];

	if (mCreatedShards[shard].load(std::memory_order_relaxed) == 0)
	{
		CR_TRY(CreateFolders(FolderOf(path.View())));
		mCreatedShards[shard].store(1, std::memory_order_relaxed);
	}

	if (!WriteChunkFile(path.View(), bytes))
	{
		mCreatedShards[shard].store(0, std::memory_order_relaxed);
		CR_TRY(CreateFolders(FolderOf(path.View())));
		mCreatedShards[shard].store(1, std::memory_order_relaxed);
		CR_TRY(WriteChunkFile(path.View(), bytes));
	}

	Array<ContentHash> evicted;

	{
		UniqueLock lock(mLock);
		RemoveLocked(hash);
		InsertLocked(hash, bytes.Size());
		CollectEvictionsLocked(evicted);
		mbDirty = true;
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

		if (!evicted.IsEmpty())
		{
			mbDirty = true;
		}
	}

	DeleteFiles(Span<const ContentHash>(evicted.Data(), evicted.Size()));
	SaveIndex();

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
		mbDirty = false;
	}

	for (std::atomic<uint8>& shard : mCreatedShards)
	{
		shard.store(0, std::memory_order_relaxed);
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
