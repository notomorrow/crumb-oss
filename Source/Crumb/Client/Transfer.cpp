// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Transfer.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/Function.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/Scheduler.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Protocol/ContentMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>
#include <atomic>
#include <utility>

#if CR_PLATFORM_WINDOWS
#	include <Core/IO/WidePath.hpp>
#	include <windows.h>
#else
#	include <cerrno>
#	include <fcntl.h>
#	include <unistd.h>
#endif

namespace CR {

namespace {

constexpr size_t kMaxRoundFiles = 1024;
constexpr uint64 kMaxRoundBytes = 1 * kGiB;
constexpr size_t kMaxDownloadUnitChunks = 256;
constexpr uint32 kPollMilliseconds = 2;

class TransferWorkerThread final : public Thread<Scheduler>
{
public:
	explicit TransferWorkerThread(Function<void()> body)
		: Thread<Scheduler>(ThreadId("Transfer", ThreadCategory::None)), mBody(std::move(body))
	{
	}

protected:
	void operator()() override
	{
		mBody();
	}

private:
	Function<void()> mBody;
};

class TransferFailure
{
public:
	void Set(RemoteError error)
	{
		UniqueLock lock(mLock);

		if (!mError.HasValue())
		{
			mError = std::move(error);
		}

		mbFailed.store(true, std::memory_order_release);
	}

	bool HasFailed() const
	{
		return mbFailed.load(std::memory_order_acquire);
	}

	RemoteError Take()
	{
		UniqueLock lock(mLock);

		return mError.HasValue() ? std::move(*mError) : RemoteError(Error(String("A transfer failed")));
	}

private:
	SpinLock mLock;
	Optional<RemoteError> mError;
	std::atomic<bool> mbFailed = false;
};

ClientResult<uint32> RunOnConnections(
	Connection& connection,
	uint32 count,
	FunctionRef<ClientResult<>(Connection& worker_connection, uint32 worker)> body,
	FunctionRef<ClientResult<>()> poll)
{
	count = std::max<uint32>(count, 1);

	if (count == 1)
	{
		ClientResult<> ran = body(connection, 0);
		ClientResult<> polled = poll();

		if (!ran)
		{
			return std::unexpected(std::move(ran.error()));
		}

		if (!polled)
		{
			return std::unexpected(std::move(polled.error()));
		}

		return 1u;
	}

	Array<Connection> extra;
	extra.Reserve(count - 1);

	for (uint32 index = 1; index < count; ++index)
	{
		ClientResult<Connection> opened = connection.OpenAnother();

		if (!opened)
		{
			if (extra.IsEmpty())
			{
				return std::unexpected(std::move(opened.error()));
			}

			break;
		}

		extra.PushBack(std::move(*opened));
	}

	const uint32 used = static_cast<uint32>(extra.Size()) + 1;
	TransferFailure worker_failure;
	TransferFailure poll_failure;
	std::atomic<uint32> finished = 0;
	Array<UniquePtr<TransferWorkerThread>> threads;
	threads.Reserve(used);

	for (uint32 worker = 0; worker < used; ++worker)
	{
		Connection* worker_connection = worker == 0 ? &connection : &extra[worker - 1];

		threads.PushBack(MakeUnique<TransferWorkerThread>([&body, &worker_failure, &finished, worker_connection, worker]() {
			ClientResult<> ran = body(*worker_connection, worker);

			if (!ran)
			{
				worker_failure.Set(std::move(ran.error()));
			}

			finished.fetch_add(1, std::memory_order_acq_rel);
		}));
		threads.Back()->Start();
	}

	while (finished.load(std::memory_order_acquire) < used)
	{
		if (!poll_failure.HasFailed())
		{
			ClientResult<> polled = poll();

			if (!polled)
			{
				poll_failure.Set(std::move(polled.error()));
			}
		}

		ThreadSleep(kPollMilliseconds);
	}

	for (UniquePtr<TransferWorkerThread>& thread : threads)
	{
		thread->Join();
	}

	if (!poll_failure.HasFailed())
	{
		ClientResult<> polled = poll();

		if (!polled)
		{
			poll_failure.Set(std::move(polled.error()));
		}
	}

	if (poll_failure.HasFailed())
	{
		return std::unexpected(poll_failure.Take());
	}

	if (worker_failure.HasFailed())
	{
		return std::unexpected(worker_failure.Take());
	}

	return used;
}

Result<> WriteFileAt(StringView path, uint64 offset, ConstByteView bytes)
{
#if CR_PLATFORM_WINDOWS
	CR_TRY_ASSIGN(const Array<wchar_t> wide, ToWidePath(path));
	HANDLE handle = CreateFileW(
		wide.Data(),
		GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (handle == INVALID_HANDLE_VALUE)
	{
		return CR_MAKE_ERROR("Can't open {} to write a chunk into it", path);
	}

	size_t written = 0;

	while (written < bytes.Size())
	{
		OVERLAPPED overlapped{};
		const uint64 position = offset + written;
		overlapped.Offset = static_cast<DWORD>(position & 0xFFFFFFFFu);
		overlapped.OffsetHigh = static_cast<DWORD>(position >> 32);
		const DWORD request = static_cast<DWORD>(std::min<size_t>(bytes.Size() - written, 1u << 30));
		DWORD done = 0;

		if (!WriteFile(handle, bytes.Data() + written, request, &done, &overlapped) || done == 0)
		{
			CloseHandle(handle);

			return CR_MAKE_ERROR("Can't write a chunk into {}", path);
		}

		written += done;
	}

	CloseHandle(handle);

	return {};
#else
	const String text(path);
	int descriptor = -1;

	do
	{
		descriptor = ::open(text.CStr(), O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
	} while (descriptor < 0 && errno == EINTR);

	if (descriptor < 0)
	{
		return CR_MAKE_ERROR("Can't open {} to write a chunk into it", path);
	}

	size_t written = 0;

	while (written < bytes.Size())
	{
		const ssize_t done = ::pwrite(
			descriptor,
			bytes.Data() + written,
			bytes.Size() - written,
			static_cast<off_t>(offset + written));

		if (done < 0 && errno == EINTR)
		{
			continue;
		}

		if (done <= 0)
		{
			::close(descriptor);

			return CR_MAKE_ERROR("Can't write a chunk into {}", path);
		}

		written += static_cast<size_t>(done);
	}

	if (::close(descriptor) != 0)
	{
		return CR_MAKE_ERROR("Can't finish writing {}", path);
	}

	return {};
#endif
}

Result<Array<WireChunk>> EncodeChunks(Array<ContentHash>& hashes, Array<ByteBuffer>& raw, TaskSystem* tasks)
{
	Array<WireChunk> encoded;
	encoded.Resize(raw.Size());
	Array<Optional<Error>> errors;
	errors.Resize(raw.Size());

	auto encode_one = [&](uint32 index) {
		Result<EncodedChunk> chunk = EncodeChunk(raw[index].ToByteView());

		if (!chunk)
		{
			errors[index] = std::move(chunk.error());

			return;
		}

		WireChunk& wire = encoded[index];
		wire.Hash = hashes[index];
		wire.Codec = chunk->Codec;
		wire.Size = static_cast<uint32>(raw[index].Size());
		wire.Bytes = std::move(chunk->Bytes);
	};

	if (tasks != nullptr && tasks->IsRunning() && raw.Size() > 1)
	{
		tasks->ParallelForEach(static_cast<uint32>(raw.Size()), encode_one);
	}
	else
	{
		for (uint32 index = 0; index < raw.Size(); ++index)
		{
			encode_one(index);
		}
	}

	for (Optional<Error>& error : errors)
	{
		if (error.HasValue())
		{
			return std::unexpected(std::move(*error));
		}
	}

	return encoded;
}

struct UploadChunkRef
{
	uint32 Source = 0;
	uint32 Chunk = 0;
};

class StoredRangeReader
{
public:
	Result<> Open(StringView path, const FileType& type)
	{
		mPosition = 0;
		mWindow = ConstByteView();

		return mReader.Open(path, type);
	}

	Result<> ReadRange(uint64 offset, uint32 size, ByteBuffer& out_bytes)
	{
		out_bytes.SetSize(size, false);
		size_t filled = 0;

		while (filled < size)
		{
			if (mWindow.IsEmpty())
			{
				CR_TRY_ASSIGN(mWindow, mReader.Read());

				if (mWindow.IsEmpty())
				{
					return CR_MAKE_ERROR("The file ended before the chunks it was cut into");
				}
			}

			const uint64 want = offset + filled;

			if (mPosition < want)
			{
				const uint64 skip = std::min<uint64>(want - mPosition, mWindow.Size());
				mWindow = mWindow.Slice(static_cast<size_t>(skip));
				mPosition += skip;
				continue;
			}

			const size_t take = std::min<size_t>(size - filled, mWindow.Size());
			Memory::Copy(out_bytes.Data() + filled, mWindow.Data(), take);
			mWindow = mWindow.Slice(take);
			mPosition += take;
			filled += take;
		}

		return {};
	}

private:
	StoredFormReader mReader;
	ConstByteView mWindow;
	uint64 mPosition = 0;
};

class UploadWorker
{
public:
	UploadWorker(Connection& connection, Span<const UploadSource> sources, TaskSystem* tasks)
		: mConnection(connection), mSources(sources), mpTasks(tasks)
	{
	}

	ClientResult<> SendUnit(Span<const UploadChunkRef> unit)
	{
		uint32 open_source = ~uint32(0);
		StoredRangeReader text_reader;

		for (const UploadChunkRef& ref : unit)
		{
			const UploadSource& source = mSources[ref.Source];
			const ContentChunk& chunk = source.Chunks[ref.Chunk];
			ByteBuffer bytes;

			if (source.Type.Base == EFileTypeBase::Text)
			{
				if (open_source != ref.Source)
				{
					CR_TRY(text_reader.Open(source.LocalPath.View(), source.Type));
					open_source = ref.Source;
				}

				CR_TRY(text_reader.ReadRange(chunk.Offset, chunk.Size, bytes));
			}
			else
			{
				CR_TRY_ASSIGN(bytes, ReadFileBytes(source.LocalPath.View(), chunk.Offset, chunk.Size));

				if (bytes.Size() != chunk.Size)
				{
					return RemoteError(CR_MAKE_ERROR("{} is shorter than when it was chunked", source.LocalPath));
				}
			}

			if (HashContent(bytes.ToByteView()) != chunk.Hash)
			{
				return RemoteError(CR_MAKE_ERROR(
					"{} changed since it was chunked; run the command again",
					source.LocalPath));
			}

			mPendingBytes += bytes.Size();
			mPendingHashes.PushBack(chunk.Hash);
			mPendingRaw.PushBack(std::move(bytes));

			if (mPendingBytes >= kTransferUnitBytes)
			{
				CR_TRY(EncodePending());
			}
		}

		return {};
	}

	ClientResult<> Finish()
	{
		CR_TRY(EncodePending());

		if (!mBatcher.IsEmpty())
		{
			CR_TRY(SendBatch());
		}

		return {};
	}

	UploadStats Stats;

private:
	ClientResult<> EncodePending()
	{
		if (mPendingRaw.IsEmpty())
		{
			return {};
		}

		for (const ByteBuffer& raw : mPendingRaw)
		{
			Stats.RawBytes += raw.Size();
		}

		CR_TRY_ASSIGN(Array<WireChunk> encoded, EncodeChunks(mPendingHashes, mPendingRaw, mpTasks));
		mPendingRaw.Clear();
		mPendingHashes.Clear();
		mPendingBytes = 0;

		for (WireChunk& chunk : encoded)
		{
			if (!mBatcher.HasRoomFor(chunk.Bytes.Size()))
			{
				CR_TRY(SendBatch());
			}

			Stats.WireBytes += chunk.Bytes.Size();
			mBatcher.Add(std::move(chunk));
		}

		return {};
	}

	ClientResult<> SendBatch()
	{
		PutChunksRequest request;
		request.Chunks = mBatcher.Take();
		const uint64 count = request.Chunks.Size();
		CR_TRY_ASSIGN(const PutChunksResponse response, mConnection.Request<PutChunksResponse>(request));
		Stats.ChunksSent += count;
		Stats.ChunksStored += response.StoredCount;
		++Stats.Requests;

		return {};
	}

	Connection& mConnection;
	Span<const UploadSource> mSources;
	TaskSystem* mpTasks = nullptr;
	Array<ContentHash> mPendingHashes;
	Array<ByteBuffer> mPendingRaw;
	uint64 mPendingBytes = 0;
	ChunkBatcher mBatcher;
};

Array<Array<UploadChunkRef>> PlanUploadUnits(Span<const UploadSource> sources, Span<const ContentHash> missing)
{
	HashSet<ContentHash> wanted;

	for (const ContentHash& hash : missing)
	{
		wanted.Insert(hash);
	}

	Array<Array<UploadChunkRef>> units;
	Array<UploadChunkRef> current;
	uint64 current_bytes = 0;

	auto close_unit = [&]() {
		if (!current.IsEmpty())
		{
			units.PushBack(std::move(current));
			current = Array<UploadChunkRef>();
			current_bytes = 0;
		}
	};

	for (uint32 source_index = 0; source_index < sources.Size() && wanted.Size() != 0; ++source_index)
	{
		const UploadSource& source = sources[source_index];
		const bool text = source.Type.Base == EFileTypeBase::Text;

		for (uint32 chunk_index = 0; chunk_index < source.Chunks.Size(); ++chunk_index)
		{
			const ContentChunk& chunk = source.Chunks[chunk_index];

			if (!wanted.Erase(chunk.Hash))
			{
				continue;
			}

			if (!text && current_bytes + chunk.Size > kTransferUnitBytes)
			{
				close_unit();
			}

			current.PushBack(UploadChunkRef{source_index, chunk_index});
			current_bytes += chunk.Size;
		}

		if (text && current_bytes >= kTransferUnitBytes)
		{
			close_unit();
		}
	}

	close_unit();

	return units;
}

void AddStats(UploadStats& total, const UploadStats& part)
{
	total.ChunksSent += part.ChunksSent;
	total.ChunksStored += part.ChunksStored;
	total.RawBytes += part.RawBytes;
	total.WireBytes += part.WireBytes;
	total.Requests += part.Requests;
}

void AddStats(DownloadStats& total, const DownloadStats& part)
{
	total.FilesPlaced += part.FilesPlaced;
	total.ChunksFromCache += part.ChunksFromCache;
	total.ChunksFetched += part.ChunksFetched;
	total.RawBytes += part.RawBytes;
	total.WireBytes += part.WireBytes;
	total.Requests += part.Requests;
}

struct ChunkTarget
{
	uint32 File = 0;
	uint64 Offset = 0;
};

struct RoundChunk
{
	ContentHash Hash;
	uint32 Size = 0;
	Array<ChunkTarget> Targets;
};

struct RoundFile
{
	size_t Index = 0;
	String TempPath;
	std::atomic<uint32> Remaining = 0;
	std::atomic<bool> bPlaced = false;
};

struct PlacedEntry
{
	size_t Index = 0;
	PlacedFile Placed;
};

class DownloadRound
{
public:
	DownloadRound(Workspace& workspace, ChunkCache* cache, Span<const DownloadFile> files)
		: mWorkspace(workspace), mpCache(cache), mFiles(files)
	{
	}

	Array<RoundChunk> Chunks;
	HashMap<ContentHash, uint32> ChunkIndex;
	Array<UniquePtr<RoundFile>> RoundFiles;

	ClientResult<> Deliver(const RoundChunk& chunk, ConstByteView bytes)
	{
		for (const ChunkTarget& target : chunk.Targets)
		{
			RoundFile& file = *RoundFiles[target.File];

			if (!bytes.IsEmpty())
			{
				CR_TRY(WriteFileAt(file.TempPath.View(), target.Offset, bytes));
			}

			if (file.Remaining.fetch_sub(1, std::memory_order_acq_rel) == 1)
			{
				CR_TRY(FinishFile(file));
			}
		}

		return {};
	}

	ClientResult<> FinishFile(RoundFile& file)
	{
		const DownloadFile& wanted = mFiles[file.Index];

		if (!FileExists(file.TempPath.View()))
		{
			CR_TRY(WriteFileAt(file.TempPath.View(), 0, ConstByteView()));
		}

		CR_TRY_ASSIGN(const StoredFormHash hashed, HashStoredForm(file.TempPath.View(), FileType::Default(EFileTypeBase::Binary)));

		if (hashed.Id != wanted.ContentId || hashed.Size != wanted.Size)
		{
			return RemoteError(CR_MAKE_ERROR(
				"{} was assembled as {} ({} bytes) where its content id is {} ({} bytes)",
				wanted.StreamPath,
				hashed.Id,
				hashed.Size,
				wanted.ContentId,
				wanted.Size));
		}

		CR_TRY_ASSIGN(const PlacedFile placed, PlaceFile(mWorkspace, file.TempPath.View(), wanted.StreamPath.View(), wanted.Type));
		file.bPlaced.store(true, std::memory_order_release);

		UniqueLock lock(mPlacedLock);
		mPlaced.PushBack(PlacedEntry{file.Index, placed});

		return {};
	}

	ClientResult<> DrainPlaced(PlacedFileCallback on_placed, DownloadStats& stats)
	{
		Array<PlacedEntry> placed;

		{
			UniqueLock lock(mPlacedLock);
			placed = std::move(mPlaced);
			mPlaced = Array<PlacedEntry>();
		}

		for (const PlacedEntry& entry : placed)
		{
			++stats.FilesPlaced;
			CR_TRY(on_placed(entry.Index, entry.Placed));
		}

		return {};
	}

	void RemoveLeftovers()
	{
		for (UniquePtr<RoundFile>& file : RoundFiles)
		{
			if (!file->bPlaced.load(std::memory_order_acquire))
			{
				(void)RemoveFile(file->TempPath.View());
			}
		}
	}

	ChunkCache* GetCache() const
	{
		return mpCache;
	}

private:
	Workspace& mWorkspace;
	ChunkCache* mpCache = nullptr;
	Span<const DownloadFile> mFiles;
	SpinLock mPlacedLock;
	Array<PlacedEntry> mPlaced;
};

ClientResult<> FetchUnit(Connection& connection, DownloadRound& round, Span<const uint32> unit, DownloadStats& stats)
{
	GetChunksRequest request;
	request.Hashes.Reserve(unit.Size());

	for (const uint32 chunk_index : unit)
	{
		request.Hashes.PushBack(round.Chunks[chunk_index].Hash);
	}

	size_t received = 0;
	CR_TRY(connection.RequestStream<GetChunksResponse>(request, [&](GetChunksResponse&& frame) -> Result<> {
		for (WireChunk& wire : frame.Chunks)
		{
			if (received >= unit.Size())
			{
				return CR_MAKE_ERROR("The server sent more chunks than were asked for");
			}

			const RoundChunk& chunk = round.Chunks[unit[received]];

			if (wire.Hash != chunk.Hash)
			{
				return CR_MAKE_ERROR("The server sent chunk {} where {} was expected", wire.Hash, chunk.Hash);
			}

			if (wire.Size != chunk.Size)
			{
				return CR_MAKE_ERROR("The server sent chunk {} as {} bytes where its list says {}", wire.Hash, wire.Size, chunk.Size);
			}

			CR_TRY_ASSIGN(const ByteBuffer bytes, DecodeChunk(wire.Codec, wire.Bytes.ToByteView(), wire.Size, wire.Hash));
			++received;
			++stats.ChunksFetched;
			stats.RawBytes += bytes.Size();
			stats.WireBytes += wire.Bytes.Size();

			if (round.GetCache() != nullptr)
			{
				(void)round.GetCache()->Put(chunk.Hash, bytes.ToByteView());
			}

			ClientResult<> delivered = round.Deliver(chunk, bytes.ToByteView());

			if (!delivered)
			{
				return Error(delivered.error());
			}
		}

		return {};
	}));
	++stats.Requests;

	if (received != unit.Size())
	{
		return RemoteError(CR_MAKE_ERROR("The server sent {} of the {} chunks asked for", received, unit.Size()));
	}

	return {};
}

ClientResult<Array<ChunkedContent>> GetChunkLists(Connection& connection, Span<const ContentHash> contents, DownloadStats& stats)
{
	Array<ChunkedContent> lists;
	lists.Reserve(contents.Size());

	for (size_t start = 0; start < contents.Size(); start += kMaxHashesPerFrame)
	{
		const size_t count = std::min<size_t>(kMaxHashesPerFrame, contents.Size() - start);
		GetChunkListsRequest request;
		request.Contents.Reserve(count);

		for (size_t index = start; index < start + count; ++index)
		{
			request.Contents.PushBack(contents[index]);
		}

		const uint64 request_id = connection.NextRequestId();
		CR_TRY(connection.Send(request_id, request));
		CR_TRY_ASSIGN(Array<ChunkedContent> part, connection.Fail(ReceiveChunkLists(connection.GetStream(), request_id)));
		++stats.Requests;

		if (part.Size() != count)
		{
			return RemoteError(CR_MAKE_ERROR("The server sent {} chunk lists for {} contents", part.Size(), count));
		}

		for (size_t index = 0; index < count; ++index)
		{
			if (part[index].Id != contents[start + index])
			{
				return RemoteError(CR_MAKE_ERROR("The server sent the chunk list of {} where {} was asked for", part[index].Id, contents[start + index]));
			}

			lists.PushBack(std::move(part[index]));
		}
	}

	return lists;
}

ClientResult<> DownloadRoundFiles(
	Workspace& workspace,
	Connection& connection,
	ChunkCache* cache,
	Span<const DownloadFile> files,
	size_t begin,
	size_t end,
	PlacedFileCallback on_placed,
	const TransferOptions& options,
	DownloadStats& stats)
{
	DownloadRound round(workspace, cache, files);
	HashMap<ContentHash, uint32> list_index;
	Array<ContentHash> contents;

	for (size_t index = begin; index < end; ++index)
	{
		if (files[index].Size != 0 && list_index.Insert(files[index].ContentId, static_cast<uint32>(contents.Size())))
		{
			contents.PushBack(files[index].ContentId);
		}
	}

	CR_TRY_ASSIGN(const Array<ChunkedContent> lists, GetChunkLists(connection, Span<const ContentHash>(contents.Data(), contents.Size()), stats));

	for (size_t index = begin; index < end; ++index)
	{
		const DownloadFile& file = files[index];
		UniquePtr<RoundFile> round_file = MakeUnique<RoundFile>();
		round_file->Index = index;
		round_file->TempPath = workspace.MakeTempPath();
		const uint32 file_slot = static_cast<uint32>(round.RoundFiles.Size());

		if (file.Size != 0)
		{
			const ChunkedContent& list = lists[list_index.At(file.ContentId)];

			if (list.Size != file.Size)
			{
				return RemoteError(CR_MAKE_ERROR("The chunk list of {} adds up to {} bytes where the file has {}", file.StreamPath, list.Size, file.Size));
			}

			round_file->Remaining.store(static_cast<uint32>(list.Chunks.Size()), std::memory_order_relaxed);

			for (const ContentChunk& chunk : list.Chunks)
			{
				const uint32 slot = static_cast<uint32>(round.Chunks.Size());

				if (round.ChunkIndex.Insert(chunk.Hash, slot))
				{
					RoundChunk& added = round.Chunks.EmplaceBack();
					added.Hash = chunk.Hash;
					added.Size = chunk.Size;
				}

				round.Chunks[round.ChunkIndex.At(chunk.Hash)].Targets.PushBack(ChunkTarget{file_slot, chunk.Offset});
			}
		}

		round.RoundFiles.PushBack(std::move(round_file));
	}

	ClientResult<> done = [&]() -> ClientResult<> {
		for (UniquePtr<RoundFile>& file : round.RoundFiles)
		{
			if (file->Remaining.load(std::memory_order_relaxed) == 0)
			{
				CR_TRY(round.FinishFile(*file));
			}
		}

		Array<uint32> fetch;

		for (uint32 chunk_index = 0; chunk_index < round.Chunks.Size(); ++chunk_index)
		{
			const RoundChunk& chunk = round.Chunks[chunk_index];

			if (cache != nullptr && cache->Contains(chunk.Hash))
			{
				CR_TRY_ASSIGN(const Optional<ByteBuffer> cached, cache->Get(chunk.Hash));

				if (cached.HasValue() && cached->Size() == chunk.Size)
				{
					++stats.ChunksFromCache;
					CR_TRY(round.Deliver(chunk, cached->ToByteView()));
					continue;
				}
			}

			fetch.PushBack(chunk_index);
		}

		CR_TRY(round.DrainPlaced(on_placed, stats));

		Array<Array<uint32>> units;
		Array<uint32> current;
		uint64 current_bytes = 0;

		for (const uint32 chunk_index : fetch)
		{
			const uint32 size = round.Chunks[chunk_index].Size;

			if (!current.IsEmpty() && (current_bytes + size > kTransferUnitBytes || current.Size() >= kMaxDownloadUnitChunks))
			{
				units.PushBack(std::move(current));
				current = Array<uint32>();
				current_bytes = 0;
			}

			current.PushBack(chunk_index);
			current_bytes += size;
		}

		if (!current.IsEmpty())
		{
			units.PushBack(std::move(current));
		}

		if (units.IsEmpty())
		{
			return {};
		}

		const uint32 connections = static_cast<uint32>(std::min<size_t>(std::max<uint32>(options.MaxConnections, 1), units.Size()));
		std::atomic<size_t> next_unit = 0;
		Array<DownloadStats> worker_stats;
		worker_stats.Resize(connections);
		TransferFailure stop;

		auto body = [&](Connection& worker_connection, uint32 worker) -> ClientResult<> {
			for (;;)
			{
				const size_t unit = next_unit.fetch_add(1, std::memory_order_acq_rel);

				if (unit >= units.Size() || stop.HasFailed())
				{
					return {};
				}

				ClientResult<> fetched = FetchUnit(
					worker_connection,
					round,
					Span<const uint32>(units[unit].Data(), units[unit].Size()),
					worker_stats[worker]);

				if (!fetched)
				{
					stop.Set(RemoteError());

					return fetched;
				}
			}
		};

		auto poll = [&]() -> ClientResult<> {
			ClientResult<> drained = round.DrainPlaced(on_placed, stats);

			if (!drained)
			{
				stop.Set(RemoteError());
			}

			return drained;
		};
		CR_TRY_ASSIGN(const uint32 used, RunOnConnections(connection, connections, body, poll));
		stats.Connections = std::max(stats.Connections, used);

		for (const DownloadStats& part : worker_stats)
		{
			AddStats(stats, part);
		}

		return {};
	}();

	round.RemoveLeftovers();

	return done;
}

} // namespace

ClientResult<UploadStats> UploadChunks(
	Connection& connection,
	Span<const UploadSource> sources,
	Span<const ContentHash> missing,
	const TransferOptions& options)
{
	UploadStats stats;
	const Array<Array<UploadChunkRef>> units = PlanUploadUnits(sources, missing);

	if (units.IsEmpty())
	{
		return stats;
	}

	const uint32 connections = static_cast<uint32>(std::min<size_t>(std::max<uint32>(options.MaxConnections, 1), units.Size()));
	std::atomic<size_t> next_unit = 0;
	Array<UploadStats> worker_stats;
	worker_stats.Resize(connections);
	TransferFailure stop;

	auto body = [&](Connection& worker_connection, uint32 worker) -> ClientResult<> {
		UploadWorker uploader(worker_connection, sources, options.pTasks);

		ClientResult<> sent = [&]() -> ClientResult<> {
			for (;;)
			{
				const size_t unit = next_unit.fetch_add(1, std::memory_order_acq_rel);

				if (unit >= units.Size() || stop.HasFailed())
				{
					break;
				}

				CR_TRY(uploader.SendUnit(Span<const UploadChunkRef>(units[unit].Data(), units[unit].Size())));
			}

			return uploader.Finish();
		}();

		worker_stats[worker] = uploader.Stats;

		if (!sent)
		{
			stop.Set(RemoteError());
		}

		return sent;
	};

	auto poll = []() -> ClientResult<> {
		return {};
	};
	CR_TRY_ASSIGN(stats.Connections, RunOnConnections(connection, connections, body, poll));

	for (const UploadStats& part : worker_stats)
	{
		AddStats(stats, part);
	}

	return stats;
}

ClientResult<UploadStats> UploadMissingChunks(
	Connection& connection,
	Span<const UploadSource> sources,
	const TransferOptions& options)
{
	HashSet<ContentHash> seen;
	Array<ContentHash> missing;
	Array<ContentHash> pending;

	auto ask = [&]() -> ClientResult<> {
		if (pending.IsEmpty())
		{
			return {};
		}

		HasChunksRequest request;
		request.Hashes = std::move(pending);
		pending = Array<ContentHash>();
		CR_TRY_ASSIGN(HasChunksResponse response, connection.Request<HasChunksResponse>(request));

		for (const ContentHash& hash : response.Missing)
		{
			missing.PushBack(hash);
		}

		return {};
	};

	for (const UploadSource& source : sources)
	{
		for (const ContentChunk& chunk : source.Chunks)
		{
			if (!seen.Insert(chunk.Hash))
			{
				continue;
			}

			pending.PushBack(chunk.Hash);

			if (pending.Size() >= kMaxHashesPerFrame)
			{
				CR_TRY(ask());
			}
		}
	}

	CR_TRY(ask());

	return UploadChunks(connection, sources, Span<const ContentHash>(missing.Data(), missing.Size()), options);
}

ClientResult<DownloadStats> DownloadFiles(
	Workspace& workspace,
	Connection& connection,
	ChunkCache* cache,
	Span<const DownloadFile> files,
	PlacedFileCallback on_placed,
	const TransferOptions& options)
{
	DownloadStats stats;
	size_t begin = 0;

	while (begin < files.Size())
	{
		size_t end = begin;
		uint64 bytes = 0;

		while (end < files.Size() && end - begin < kMaxRoundFiles && (end == begin || bytes + files[end].Size <= kMaxRoundBytes))
		{
			bytes += files[end].Size;
			++end;
		}

		CR_TRY(DownloadRoundFiles(workspace, connection, cache, files, begin, end, on_placed, options, stats));
		begin = end;
	}

	return stats;
}

ClientResult<DownloadStats> ReadContent(
	Connection& connection,
	ChunkCache* cache,
	const ContentHash& content_id,
	uint64 size,
	ContentSink sink)
{
	DownloadStats stats;

	if (size == 0)
	{
		if (HashContent(ConstByteView()) != content_id)
		{
			return RemoteError(CR_MAKE_ERROR("Content {} has no bytes but isn't the empty content", content_id));
		}

		return stats;
	}

	CR_TRY_ASSIGN(const Array<ChunkedContent> lists, GetChunkLists(connection, Span<const ContentHash>(&content_id, 1), stats));
	const ChunkedContent& list = lists[0];

	if (list.Size != size)
	{
		return RemoteError(CR_MAKE_ERROR("The chunk list of {} adds up to {} bytes where {} were expected", content_id, list.Size, size));
	}

	ContentHasher hasher;
	size_t begin = 0;

	while (begin < list.Chunks.Size())
	{
		size_t end = begin;
		uint64 bytes = 0;

		while (end < list.Chunks.Size() &&
		       end - begin < kMaxDownloadUnitChunks &&
		       (end == begin || bytes + list.Chunks[end].Size <= kTransferUnitBytes))
		{
			bytes += list.Chunks[end].Size;
			++end;
		}

		HashMap<ContentHash, ByteBuffer> group;
		HashSet<ContentHash> requested_hashes;
		GetChunksRequest request;

		for (size_t index = begin; index < end; ++index)
		{
			const ContentChunk& chunk = list.Chunks[index];

			if (group.Contains(chunk.Hash))
			{
				continue;
			}

			if (cache != nullptr && cache->Contains(chunk.Hash))
			{
				CR_TRY_ASSIGN(Optional<ByteBuffer> cached, cache->Get(chunk.Hash));

				if (cached.HasValue() && cached->Size() == chunk.Size)
				{
					++stats.ChunksFromCache;
					group.Insert(chunk.Hash, std::move(*cached));
					continue;
				}
			}

			if (requested_hashes.Insert(chunk.Hash))
			{
				request.Hashes.PushBack(chunk.Hash);
			}
		}

		if (!request.Hashes.IsEmpty())
		{
			HashMap<ContentHash, uint32> sizes;

			for (size_t index = begin; index < end; ++index)
			{
				sizes.Insert(list.Chunks[index].Hash, list.Chunks[index].Size);
			}

			CR_TRY(connection.RequestStream<GetChunksResponse>(request, [&](GetChunksResponse&& frame) -> Result<> {
				for (WireChunk& wire : frame.Chunks)
				{
					if (!sizes.Contains(wire.Hash) || sizes.At(wire.Hash) != wire.Size)
					{
						return CR_MAKE_ERROR("The server sent chunk {}, which wasn't asked for", wire.Hash);
					}

					CR_TRY_ASSIGN(ByteBuffer decoded, DecodeChunk(wire.Codec, wire.Bytes.ToByteView(), wire.Size, wire.Hash));
					++stats.ChunksFetched;
					stats.RawBytes += decoded.Size();
					stats.WireBytes += wire.Bytes.Size();

					if (cache != nullptr)
					{
						(void)cache->Put(wire.Hash, decoded.ToByteView());
					}

					group.Insert(wire.Hash, std::move(decoded));
				}

				return {};
			}));
			++stats.Requests;
		}

		for (size_t index = begin; index < end; ++index)
		{
			const ContentChunk& chunk = list.Chunks[index];

			if (!group.Contains(chunk.Hash))
			{
				return RemoteError(CR_MAKE_ERROR("The server didn't send chunk {} of {}", chunk.Hash, content_id));
			}

			const ConstByteView chunk_bytes = group.At(chunk.Hash).ToByteView();
			hasher.Update(chunk_bytes);
			CR_TRY(sink(chunk_bytes));
		}

		begin = end;
	}

	if (hasher.Finish() != content_id)
	{
		return RemoteError(CR_MAKE_ERROR("The chunks of {} don't hash to its id", content_id));
	}

	stats.Connections = 1;

	return stats;
}

} // namespace CR
