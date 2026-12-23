// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Result.hpp>
#include <Core/Threads/CountingSemaphore.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

#include <Crumb/Common/Database/Database.hpp>

#include <shared_mutex>

namespace CR {

class DatabasePool
{
public:
	class WriterAccess
	{
	public:
		WriterAccess(WriterAccess&&) noexcept = default;
		WriterAccess& operator=(WriterAccess&&) noexcept = default;
		WriterAccess(const WriterAccess&) = delete;
		WriterAccess& operator=(const WriterAccess&) = delete;

		CR_FORCEINLINE Database& Get() const
		{
			return *mpDatabase;
		}

		CR_FORCEINLINE Database* operator->() const
		{
			return mpDatabase;
		}

	private:
		friend class DatabasePool;

		WriterAccess(std::shared_mutex& lock, Database& database) : mLock(lock), mpDatabase(&database) {}

		UniqueLock<std::shared_mutex> mLock;
		Database* mpDatabase = nullptr;
	};

	class ReaderAccess
	{
	public:
		ReaderAccess(ReaderAccess&& other) noexcept;
		ReaderAccess& operator=(ReaderAccess&& other) noexcept;
		ReaderAccess(const ReaderAccess&) = delete;
		ReaderAccess& operator=(const ReaderAccess&) = delete;
		~ReaderAccess();

		CR_FORCEINLINE Database& Get() const
		{
			return *mpDatabase;
		}

		CR_FORCEINLINE Database* operator->() const
		{
			return mpDatabase;
		}

	private:
		friend class DatabasePool;

		ReaderAccess(DatabasePool& pool, uint32 index);

		DatabasePool* mpPool = nullptr;
		Database* mpDatabase = nullptr;
		uint32 mIndex = 0;
	};

	DatabasePool() = default;
	DatabasePool(const DatabasePool&) = delete;
	DatabasePool& operator=(const DatabasePool&) = delete;
	~DatabasePool();

	Result<> Open(StringView path, uint32 reader_count, bool create);

	void Close();

	CR_FORCEINLINE bool IsOpen() const
	{
		return mWriter.IsOpen();
	}

	CR_FORCEINLINE uint32 GetReaderCount() const
	{
		return static_cast<uint32>(mReaders.Size());
	}

	WriterAccess AcquireWriter();

	ReaderAccess AcquireReader();

	Optional<ReaderAccess> TryAcquireReader();

private:
	void ReleaseReader(uint32 index);
	ReaderAccess TakeFreeReader();

	Database mWriter;

	std::shared_mutex mWriterLock;

	Array<Database> mReaders;

	Array<uint32> mFreeReaders;
	SpinLock mFreeLock;

	CountingSemaphore mFreeCount{0};
};

} // namespace CR
