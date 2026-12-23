// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Database/DatabasePool.hpp>

#include <Core/Assert.hpp>
#include <Core/Format.hpp>

#include <utility>

namespace CR {

namespace {

constexpr uint32 kReaderWaitMs = 1000;

} // namespace

DatabasePool::ReaderAccess::ReaderAccess(DatabasePool& pool, uint32 index)
	: mpPool(&pool),
	  mpDatabase(&pool.mReaders[index]),
	  mIndex(index)
{
}

DatabasePool::ReaderAccess::ReaderAccess(ReaderAccess&& other) noexcept
	: mpPool(std::exchange(other.mpPool, nullptr)),
	  mpDatabase(std::exchange(other.mpDatabase, nullptr)),
	  mIndex(other.mIndex)
{
}

DatabasePool::ReaderAccess& DatabasePool::ReaderAccess::operator=(ReaderAccess&& other) noexcept
{
	if (this != &other)
	{
		if (mpPool != nullptr)
		{
			mpPool->ReleaseReader(mIndex);
		}

		mpPool = std::exchange(other.mpPool, nullptr);
		mpDatabase = std::exchange(other.mpDatabase, nullptr);
		mIndex = other.mIndex;
	}

	return *this;
}

DatabasePool::ReaderAccess::~ReaderAccess()
{
	if (mpPool != nullptr)
	{
		mpPool->ReleaseReader(mIndex);
	}
}

DatabasePool::~DatabasePool()
{
	Close();
}

Result<> DatabasePool::Open(StringView path, uint32 reader_count, bool create)
{
	CR_ASSERT(!IsOpen(), "The database pool is already open");

	if (reader_count == 0)
	{
		return CR_MAKE_ERROR("A database pool for {} needs at least one reader", path);
	}

	const EDatabaseOpenFlags writer_flags = create ? EDatabaseOpenFlags::Create : EDatabaseOpenFlags::None;
	CR_TRY_ASSIGN(mWriter, Database::Open(path, writer_flags));

	for (uint32 index = 0; index < reader_count; ++index)
	{
		Result<Database> reader = Database::Open(path, EDatabaseOpenFlags::ReadOnly);

		if (!reader.has_value())
		{
			mReaders.Clear();
			mWriter.Close();

			return std::unexpected(std::move(reader).error());
		}

		mReaders.PushBack(std::move(*reader));
	}

	for (uint32 index = 0; index < reader_count; ++index)
	{
		mFreeReaders.PushBack(index);
		mFreeCount.Release();
	}

	return {};
}

void DatabasePool::Close()
{
	CR_ASSERT(mFreeReaders.Size() == mReaders.Size(), "A database pool closed while a reader is held");

	while (mFreeCount.TryAcquire())
	{
	}

	mFreeReaders.Clear();
	mReaders.Clear();
	mWriter.Close();
}

DatabasePool::WriterAccess DatabasePool::AcquireWriter()
{
	CR_ASSERT(IsOpen(), "The database pool is not open");

	return WriterAccess(mWriterLock, mWriter);
}

DatabasePool::ReaderAccess DatabasePool::AcquireReader()
{
	CR_ASSERT(IsOpen(), "The database pool is not open");

	while (!mFreeCount.TryAcquireFor(kReaderWaitMs))
	{
	}

	return TakeFreeReader();
}

Optional<DatabasePool::ReaderAccess> DatabasePool::TryAcquireReader()
{
	CR_ASSERT(IsOpen(), "The database pool is not open");

	if (!mFreeCount.TryAcquire())
	{
		return {};
	}

	return TakeFreeReader();
}

DatabasePool::ReaderAccess DatabasePool::TakeFreeReader()
{
	UniqueLock lock(mFreeLock);
	const uint32 index = mFreeReaders.Back();
	mFreeReaders.PopBack();

	return ReaderAccess(*this, index);
}

void DatabasePool::ReleaseReader(uint32 index)
{
	{
		UniqueLock lock(mFreeLock);
		mFreeReaders.PushBack(index);
	}

	mFreeCount.Release();
}

} // namespace CR
