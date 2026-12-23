// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Store/ChunkStore.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Database/DatabaseSchema.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Server/Store/LooseChunkFile.hpp>

namespace CR {

namespace {

constexpr StringView kSchemaSteps[] = {
	"CREATE TABLE SmallChunks ("
	"Hash BLOB PRIMARY KEY NOT NULL, "
	"Codec INTEGER NOT NULL, "
	"Size INTEGER NOT NULL, "
	"Bytes BLOB NOT NULL)",
};

constexpr size_t kLooseSubPathLength = 3 + ContentHash::kTextLength;

ConstByteView HashBytes(const ContentHash& hash)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(hash.Bytes), ContentHash::kSize);
}

Optional<ContentHash> ReadHashColumn(const Statement& statement, int32 column)
{
	const ConstByteView blob = statement.GetBlob(column);

	if (blob.Size() != ContentHash::kSize)
	{
		return {};
	}

	ContentHash hash;
	Memory::Copy(reinterpret_cast<std::byte*>(hash.Bytes), blob.Data(), ContentHash::kSize);

	return hash;
}

Optional<ContentHash> ParseLooseSubPath(uint32 first, StringView sub_path)
{
	if (sub_path.Size() != kLooseSubPathLength || sub_path[2] != '/')
	{
		return {};
	}

	const Optional<ContentHash> hash = ContentHash::TryParse(sub_path.Substring(3));

	if (!hash.HasValue() || hash->Bytes[0] != first)
	{
		return {};
	}

	char text[ContentHash::kTextLength];
	hash->WriteText(text);
	const String expected = Format("{:02x}/{}", hash->Bytes[1], StringView(text, sizeof(text)));

	if (expected.View() != sub_path)
	{
		return {};
	}

	return hash;
}

bool IsStaleTemporaryFile(const ListedFile& file, uint32 min_age_seconds)
{
	return file.Path.View().EndsWith(ChunkStore::kTemporarySuffix) &&
	       GetSecondsSinceWriteTime(file.WriteTime) >= static_cast<int64>(min_age_seconds);
}

Result<> CheckChunkToPut(const ContentHash& hash, EChunkCodec codec, ConstByteView encoded, uint32 size)
{
	if (size > ChunkStore::kMaxChunkSize || encoded.Size() > ChunkStore::kMaxChunkSize)
	{
		return CR_MAKE_ERROR(
			"The chunk {} is too large to store, {} bytes encoded as {}",
			hash,
			size,
			encoded.Size());
	}

	if (Result<> checked = VerifyChunk(codec, encoded, size, hash); !checked.has_value())
	{
		return CR_MAKE_ERROR("The chunk {} was refused: {}", hash, checked.error().Message());
	}

	return {};
}

constexpr int64 kSmallRowsPerPage = 256;

struct SmallChunkRow
{
	Optional<ContentHash> Hash;
	size_t HashSize = 0;
	int64 Codec = 0;
	int64 Size = 0;
	uint64 StoredSize = 0;
	ByteBuffer Bytes;
};

Result<> ForEachSmallRow(DatabasePool& pool, bool with_bytes, FunctionRef<Result<>(const SmallChunkRow& row)> on_row)
{
	Array<SmallChunkRow> page;
	ByteBuffer last_key;
	bool first_page = true;

	while (true)
	{
		page.Clear();

		{
			DatabasePool::ReaderAccess reader = pool.AcquireReader();
			const StringView sql = first_page
			                           ? StringView("SELECT Hash, Codec, Size, length(Bytes), iif(?2, Bytes, NULL) FROM SmallChunks "
			                                        "ORDER BY Hash LIMIT ?1")
			                           : StringView("SELECT Hash, Codec, Size, length(Bytes), iif(?2, Bytes, NULL) FROM SmallChunks "
			                                        "WHERE Hash > ?3 ORDER BY Hash LIMIT ?1");
			CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql));
			CR_TRY(statement.BindInt64(1, kSmallRowsPerPage));
			CR_TRY(statement.BindInt64(2, with_bytes ? 1 : 0));

			if (!first_page)
			{
				CR_TRY(statement.BindBlob(3, last_key.ToByteView()));
			}

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, statement.Step());

				if (!has_row)
				{
					break;
				}

				SmallChunkRow& row = page.EmplaceBack();
				row.Hash = ReadHashColumn(statement, 0);
				row.HashSize = statement.GetBlob(0).Size();
				row.Codec = statement.GetInt64(1);
				row.Size = statement.GetInt64(2);
				row.StoredSize = static_cast<uint64>(statement.GetInt64(3));

				if (with_bytes)
				{
					row.Bytes = ByteBuffer(statement.GetBlob(4));
				}

				last_key = ByteBuffer(statement.GetBlob(0));
			}
		}

		for (const SmallChunkRow& row : page)
		{
			CR_TRY(on_row(row));
		}

		if (page.Size() < static_cast<size_t>(kSmallRowsPerPage))
		{
			return {};
		}

		first_page = false;
	}
}

Result<> CheckStoredFields(int64 codec, int64 size)
{
	if (codec != static_cast<int64>(EChunkCodec::None) && codec != static_cast<int64>(EChunkCodec::Zstd))
	{
		return CR_MAKE_ERROR("The chunk has an unknown codec, {}", codec);
	}

	if (size < 0 || size > ChunkStore::kMaxChunkSize)
	{
		return CR_MAKE_ERROR("The chunk has an impossible size, {}", size);
	}

	return {};
}

} // namespace

Result<> ChunkStore::Open(StringView folder, uint32 reader_count)
{
	if (IsOpen())
	{
		return CR_MAKE_ERROR("The chunk store at {} is already open", mFolder);
	}

	CR_TRY(CreateFolders(folder));
	mFolder = String(folder);
	CR_TRY(mPool.Open(JoinPath(folder, kSmallDatabaseName).View(), reader_count < 1 ? 1 : reader_count, true));

	Result<> setup;

	{
		DatabasePool::WriterAccess writer = mPool.AcquireWriter();
		setup = writer->Execute("PRAGMA synchronous=FULL");

		if (setup.has_value())
		{
			Result<uint32> migrated = MigrateDatabase(writer.Get(), kSchemaSteps);

			if (!migrated.has_value())
			{
				setup = std::unexpected(std::move(migrated).error());
			}
		}
	}

	if (!setup.has_value())
	{
		mPool.Close();

		return setup;
	}

	const uint32 first_folder = static_cast<uint32>(UUID().Data0 % 65536);
	(void)RemoveStaleTemporaryFilesIn(first_folder, kStaleSweepFoldersPerOpen, kStaleTemporarySeconds);

	return {};
}

void ChunkStore::Close()
{
	mPool.Close();
}

String ChunkStore::GetLoosePath(const ContentHash& hash) const
{
	return Format("{}/{:02x}/{:02x}/{}", mFolder, hash.Bytes[0], hash.Bytes[1], hash);
}

Result<> ChunkStore::BackupSmallDatabase(StringView destination_path)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();

	return reader->BackupTo(destination_path);
}

Result<bool> ChunkStore::HasSmall(Database& reader, const ContentHash& hash)
{
	CR_TRY_ASSIGN(Statement statement, reader.Prepare("SELECT 1 FROM SmallChunks WHERE Hash = ?1"));
	CR_TRY(statement.BindBlob(1, HashBytes(hash)));

	return statement.Step();
}

Result<bool> ChunkStore::Has(const ContentHash& hash)
{
	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(const bool small, HasSmall(reader.Get(), hash));

		if (small)
		{
			return true;
		}
	}

	return FileExists(GetLoosePath(hash).View());
}

Result<> ChunkStore::FindMissing(Span<const ContentHash> hashes, Array<ContentHash>& out_missing)
{
	Array<ContentHash> check_loose;

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Statement statement, reader->Prepare("SELECT 1 FROM SmallChunks WHERE Hash = ?1"));

		for (const ContentHash& hash : hashes)
		{
			statement.Reset();
			CR_TRY(statement.BindBlob(1, HashBytes(hash)));
			CR_TRY_ASSIGN(const bool small, statement.Step());

			if (!small)
			{
				check_loose.PushBack(hash);
			}
		}
	}

	for (const ContentHash& hash : check_loose)
	{
		if (!FileExists(GetLoosePath(hash).View()))
		{
			out_missing.PushBack(hash);
		}
	}

	return {};
}

Result<bool> ChunkStore::Put(const ContentHash& hash, EChunkCodec codec, ConstByteView encoded, uint32 size)
{
	CR_TRY(CheckChunkToPut(hash, codec, encoded, size));

	if (encoded.Size() < kSmallChunkLimit)
	{
		return PutSmall(hash, codec, encoded, size);
	}

	return PutLoose(hash, codec, encoded, size);
}

Result<> ChunkStore::PutMany(Span<const ChunkToPut> chunks, Array<bool>& out_written)
{
	out_written.Clear();
	out_written.Resize(chunks.Size(), false);

	for (const ChunkToPut& chunk : chunks)
	{
		CR_TRY(CheckChunkToPut(chunk.Hash, chunk.Codec, chunk.Encoded, chunk.Size));
	}

	Array<size_t> small_indices;

	for (size_t index = 0; index < chunks.Size(); ++index)
	{
		const ChunkToPut& chunk = chunks[index];

		if (chunk.Encoded.Size() >= kSmallChunkLimit)
		{
			CR_TRY_ASSIGN(out_written[index], PutLoose(chunk.Hash, chunk.Codec, chunk.Encoded, chunk.Size));
		}
		else if (!FileExists(GetLoosePath(chunk.Hash).View()))
		{
			small_indices.PushBack(index);
		}
	}

	if (small_indices.IsEmpty())
	{
		return {};
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(
		Statement statement,
		writer->Prepare("INSERT OR IGNORE INTO SmallChunks (Hash, Codec, Size, Bytes) VALUES (?1, ?2, ?3, ?4)"));

	for (const size_t index : small_indices)
	{
		const ChunkToPut& chunk = chunks[index];
		statement.Reset();
		CR_TRY(statement.BindAll(HashBytes(chunk.Hash), static_cast<uint32>(chunk.Codec), chunk.Size, chunk.Encoded));
		CR_TRY(statement.Run());
		out_written[index] = writer->GetNumChanges() == 1;
	}

	if (Result<> committed = transaction.Commit(); !committed.has_value())
	{
		for (const size_t index : small_indices)
		{
			out_written[index] = false;
		}

		return committed;
	}

	return {};
}

Result<bool> ChunkStore::PutSmall(const ContentHash& hash, EChunkCodec codec, ConstByteView encoded, uint32 size)
{
	if (FileExists(GetLoosePath(hash).View()))
	{
		return false;
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(
		Statement statement,
		writer->Prepare("INSERT OR IGNORE INTO SmallChunks (Hash, Codec, Size, Bytes) VALUES (?1, ?2, ?3, ?4)"));
	CR_TRY(statement.BindAll(HashBytes(hash), static_cast<uint32>(codec), size, encoded));
	CR_TRY(statement.Run());

	return writer->GetNumChanges() == 1;
}

Result<bool> ChunkStore::PutLoose(const ContentHash& hash, EChunkCodec codec, ConstByteView encoded, uint32 size)
{
	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(const bool small, HasSmall(reader.Get(), hash));

		if (small)
		{
			return false;
		}
	}

	const String path = GetLoosePath(hash);

	if (FileExists(path.View()))
	{
		return false;
	}

	const StringView folder = FolderOf(path.View());

	if (!FolderExists(folder))
	{
		CR_TRY(CreateFolders(folder));
		CR_TRY(SyncFolder(FolderOf(folder)));
		CR_TRY(SyncFolder(mFolder.View()));
	}

	const String temporary_path = Format("{}.{}{}", path, UUID().ToString(), kTemporarySuffix);

	if (Result<> written = WriteLooseChunkFile(temporary_path.View(), codec, size, encoded); !written.has_value())
	{
		(void)RemoveFile(temporary_path.View());

		return written.error();
	}

	if (FileExists(path.View()))
	{
		(void)RemoveFile(temporary_path.View());

		return false;
	}

	if (Result<> renamed = RenameFile(temporary_path.View(), path.View()); !renamed.has_value())
	{
		(void)RemoveFile(temporary_path.View());

		return renamed.error();
	}

	return true;
}

Result<Optional<StoredChunk>> ChunkStore::Get(const ContentHash& hash)
{
	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Statement statement, reader->Prepare("SELECT Codec, Size, Bytes FROM SmallChunks WHERE Hash = ?1"));
		CR_TRY(statement.BindBlob(1, HashBytes(hash)));
		CR_TRY_ASSIGN(const bool found, statement.Step());

		if (found)
		{
			if (Result<> checked = CheckStoredFields(statement.GetInt64(0), statement.GetInt64(1)); !checked.has_value())
			{
				return CR_MAKE_ERROR("The chunk {} is damaged in the store: {}", hash, checked.error().Message());
			}

			StoredChunk chunk;
			chunk.Codec = static_cast<EChunkCodec>(statement.GetInt64(0));
			chunk.Size = static_cast<uint32>(statement.GetInt64(1));
			chunk.Bytes = ByteBuffer(statement.GetBlob(2));

			return Optional<StoredChunk>(std::move(chunk));
		}
	}

	const String path = GetLoosePath(hash);

	if (!FileExists(path.View()))
	{
		return Optional<StoredChunk>();
	}

	CR_TRY_ASSIGN(LooseChunkContents contents, ReadLooseChunkFile(path.View(), kMaxChunkSize));

	if (Result<> checked = CheckStoredFields(static_cast<int64>(contents.Header.Codec), contents.Header.Size);
	    !checked.has_value())
	{
		return CR_MAKE_ERROR("The chunk {} is damaged in the store: {}", hash, checked.error().Message());
	}

	StoredChunk chunk;
	chunk.Codec = contents.Header.Codec;
	chunk.Size = contents.Header.Size;
	chunk.Bytes = std::move(contents.Payload);

	return Optional<StoredChunk>(std::move(chunk));
}

Result<> ChunkStore::Sync()
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Statement statement, writer->Prepare("PRAGMA wal_checkpoint(PASSIVE)"));
	CR_TRY_ASSIGN(const bool has_row, statement.Step());

	if (!has_row)
	{
		return CR_MAKE_ERROR("The chunk store at {} couldn't checkpoint Small.db", mFolder);
	}

	return {};
}

Result<uint64> ChunkStore::RemoveStaleTemporaryFiles(uint32 min_age_seconds)
{
	Array<ListedFile> files;
	uint64 removed = 0;

	for (uint32 first = 0; first < 256; ++first)
	{
		const String folder = Format("{}/{:02x}", mFolder, first);

		if (!FolderExists(folder.View()))
		{
			continue;
		}

		files.Clear();
		CR_TRY(ListFiles(folder.View(), {}, files));

		for (const ListedFile& file : files)
		{
			if (IsStaleTemporaryFile(file, min_age_seconds) && RemoveFile(Format("{}/{}", folder, file.Path).View()))
			{
				++removed;
			}
		}
	}

	return removed;
}

Result<uint64> ChunkStore::RemoveStaleTemporaryFilesIn(uint32 first_folder, uint32 num_folders, uint32 min_age_seconds)
{
	Array<ListedFile> files;
	uint64 removed = 0;

	for (uint32 step = 0; step < num_folders && step < 65536; ++step)
	{
		const uint32 index = (first_folder + step) % 65536;
		const String folder = Format("{}/{:02x}/{:02x}", mFolder, index >> 8, index & 255);

		if (!FolderExists(folder.View()))
		{
			continue;
		}

		files.Clear();
		CR_TRY(ListFiles(folder.View(), {}, files));

		for (const ListedFile& file : files)
		{
			if (IsStaleTemporaryFile(file, min_age_seconds) && RemoveFile(Format("{}/{}", folder, file.Path).View()))
			{
				++removed;
			}
		}
	}

	return removed;
}

Result<Optional<ByteBuffer>> ChunkStore::GetDecoded(const ContentHash& hash)
{
	CR_TRY_ASSIGN(Optional<StoredChunk> chunk, Get(hash));

	if (!chunk.HasValue())
	{
		return Optional<ByteBuffer>();
	}

	if (chunk->Codec == EChunkCodec::None)
	{
		CR_TRY(VerifyChunk(chunk->Codec, chunk->Bytes.ToByteView(), chunk->Size, hash));

		return Optional<ByteBuffer>(std::move(chunk->Bytes));
	}

	CR_TRY_ASSIGN(ByteBuffer decoded, DecodeChunk(chunk->Codec, chunk->Bytes.ToByteView(), chunk->Size, hash));

	return Optional<ByteBuffer>(std::move(decoded));
}

Result<bool> ChunkStore::Remove(const ContentHash& hash)
{
	bool removed = false;

	{
		DatabasePool::WriterAccess writer = mPool.AcquireWriter();
		CR_TRY_ASSIGN(Statement statement, writer->Prepare("DELETE FROM SmallChunks WHERE Hash = ?1"));
		CR_TRY(statement.BindBlob(1, HashBytes(hash)));
		CR_TRY(statement.Run());
		removed = writer->GetNumChanges() != 0;
	}

	if (RemoveFile(GetLoosePath(hash).View()))
	{
		removed = true;
	}

	return removed;
}

Result<> ChunkStore::ForEachLooseFile(
	FunctionRef<Result<>(const ContentHash& hash, StringView path, uint64 file_size)> on_file)
{
	Array<ListedFile> files;
	Result<> listed;

	for (uint32 first = 0; first < 256; ++first)
	{
		const String folder = Format("{}/{:02x}", mFolder, first);

		if (!FolderExists(folder.View()))
		{
			continue;
		}

		files.Clear();

		if (Result<> folder_listed = ListFiles(folder.View(), {}, files); !folder_listed.has_value())
		{
			listed = folder_listed;
		}

		for (const ListedFile& file : files)
		{
			const StringView sub_path = file.Path.View();

			const Optional<ContentHash> hash = ParseLooseSubPath(first, sub_path);

			if (!hash.HasValue())
			{
				if (IsStaleTemporaryFile(file, kStaleTemporarySeconds))
				{
					(void)RemoveFile(Format("{}/{}", folder, sub_path).View());
				}

				continue;
			}

			CR_TRY(on_file(*hash, Format("{}/{}", folder, sub_path).View(), file.Size));
		}
	}

	return listed;
}

Result<> ChunkStore::ForEachChunk(StoredChunkCallback on_chunk)
{
	CR_TRY(ForEachSmallRow(mPool, false, [&](const SmallChunkRow& row) -> Result<> {
		StoredChunkInfo chunk;
		chunk.Hash = row.Hash.GetOr(ContentHash{});
		chunk.StoredSize = row.StoredSize;
		chunk.Location = EChunkLocation::Small;

		return on_chunk(chunk);
	}));

	return ForEachLooseFile([&](const ContentHash& hash, StringView, uint64 file_size) -> Result<> {
		StoredChunkInfo chunk;
		chunk.Hash = hash;
		chunk.StoredSize = file_size > LooseChunkHeader::kSize ? file_size - LooseChunkHeader::kSize : 0;
		chunk.Location = EChunkLocation::Loose;

		return on_chunk(chunk);
	});
}

Result<ChunkStoreVerifyStats> ChunkStore::Verify(BadChunkCallback on_bad)
{
	ChunkStoreVerifyStats stats;

	const auto check = [&](const StoredChunkInfo& chunk, Result<> checked) {
		++stats.NumChunks;
		stats.StoredBytes += chunk.StoredSize;

		if (!checked.has_value())
		{
			++stats.NumBad;
			on_bad(chunk, checked.error());
		}
	};

	CR_TRY(ForEachSmallRow(mPool, true, [&](const SmallChunkRow& row) -> Result<> {
		StoredChunkInfo chunk;
		chunk.Hash = row.Hash.GetOr(ContentHash{});
		chunk.StoredSize = row.StoredSize;
		chunk.Location = EChunkLocation::Small;

		const auto decode = [&]() -> Result<> {
			if (!row.Hash.HasValue())
			{
				return CR_MAKE_ERROR("The row's hash is {} bytes long", row.HashSize);
			}

			CR_TRY(CheckStoredFields(row.Codec, row.Size));

			return VerifyChunk(
				static_cast<EChunkCodec>(row.Codec),
				row.Bytes.ToByteView(),
				static_cast<uint32>(row.Size),
				*row.Hash);
		};

		check(chunk, decode());

		return {};
	}));

	CR_TRY(ForEachLooseFile([&](const ContentHash& hash, StringView path, uint64 file_size) -> Result<> {
		StoredChunkInfo chunk;
		chunk.Hash = hash;
		chunk.StoredSize = file_size > LooseChunkHeader::kSize ? file_size - LooseChunkHeader::kSize : 0;
		chunk.Location = EChunkLocation::Loose;

		const auto decode = [&]() -> Result<> {
			CR_TRY_ASSIGN(const LooseChunkContents contents, ReadLooseChunkFile(path, kMaxChunkSize));
			CR_TRY(CheckStoredFields(static_cast<int64>(contents.Header.Codec), contents.Header.Size));

			return VerifyChunk(contents.Header.Codec, contents.Payload.ToByteView(), contents.Header.Size, hash);
		};

		check(chunk, decode());

		return {};
	}));

	return stats;
}

} // namespace CR
