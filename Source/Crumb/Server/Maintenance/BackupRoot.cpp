// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Maintenance/BackupRoot.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

namespace {

void RemoveWalSidecars(StringView db_path)
{
	(void)RemoveFile(Format("{}-wal", db_path).View());
	(void)RemoveFile(Format("{}-shm", db_path).View());
}

bool IsValidLooseChunkName(uint32 first, StringView sub_path)
{
	constexpr size_t kExpectedLength = 3 + ContentHash::kTextLength;

	if (sub_path.Size() != kExpectedLength || sub_path[2] != '/')
	{
		return false;
	}

	const Optional<ContentHash> hash = ContentHash::TryParse(sub_path.Substring(3));

	if (!hash.HasValue() || hash->Bytes[0] != first)
	{
		return false;
	}

	char text[ContentHash::kTextLength];
	hash->WriteText(text);
	const String expected = Format("{:02x}/{}", hash->Bytes[1], StringView(text, sizeof(text)));

	return expected.View() == sub_path;
}

} // namespace

Result<BackupStats> BackupServerRoot(Depot& depot, ChunkStore& store, StringView destination)
{
	if (destination.IsEmpty())
	{
		return CR_MAKE_ERROR("Backup destination folder cannot be empty");
	}

	const String dest_meta_folder = JoinPath(destination, Depot::kMetaFolder);
	const String dest_chunks_folder = GetServerChunksFolder(destination);
	CR_TRY(CreateFolders(dest_meta_folder.View()));
	CR_TRY(CreateFolders(dest_chunks_folder.View()));

	BackupStats stats;

	// Copy Meta/Crumb.db first so every chunk named by the snapshot is already in Chunks/.
	const String dest_meta_db = JoinPath(dest_meta_folder.View(), Depot::kDatabaseName);

	{
		DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
		CR_TRY(reader->BackupTo(dest_meta_db.View()));
	}

	RemoveWalSidecars(dest_meta_db.View());
	CR_TRY_ASSIGN(stats.MetaDatabaseBytes, GetFileSize(dest_meta_db.View()));

	// Copy Chunks/Small.db second with SQLite's online backup.
	const String dest_small_db = JoinPath(dest_chunks_folder.View(), ChunkStore::kSmallDatabaseName);
	CR_TRY(store.BackupSmallDatabase(dest_small_db.View()));
	RemoveWalSidecars(dest_small_db.View());
	CR_TRY_ASSIGN(stats.SmallDatabaseBytes, GetFileSize(dest_small_db.View()));

	// Copy loose chunk files incrementally; chunk files are immutable once renamed into place.
	const StringView src_chunks_folder = store.GetFolder();
	Array<ListedFile> files;

	for (uint32 first = 0; first < 256; ++first)
	{
		const String src_bucket = Format("{}/{:02x}", src_chunks_folder, first);

		if (!FolderExists(src_bucket.View()))
		{
			continue;
		}

		files.Clear();
		CR_TRY(ListFiles(src_bucket.View(), {}, files));

		for (const ListedFile& file : files)
		{
			if (!IsValidLooseChunkName(first, file.Path.View()))
			{
				continue;
			}

			const String src_path = Format("{}/{}", src_bucket, file.Path);
			const String dst_path = Format("{}/{:02x}/{}", dest_chunks_folder, first, file.Path);

			if (FileExists(dst_path.View()))
			{
				const Result<uint64> existing_size = GetFileSize(dst_path.View());

				if (existing_size.has_value() && *existing_size == file.Size)
				{
					++stats.SkippedLooseChunks;
					continue;
				}
			}

			const StringView dst_parent = FolderOf(dst_path.View());

			if (!FolderExists(dst_parent))
			{
				CR_TRY(CreateFolders(dst_parent));
			}

			CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(src_path.View()));
			CR_TRY(WriteFileAtomically(dst_path.View(), bytes.ToByteView()));
			++stats.CopiedLooseChunks;
			stats.CopiedLooseBytes += bytes.Size();
		}
	}

	return stats;
}

Result<BackupStats> BackupServerRoot(StringView root, StringView destination)
{
	if (root.IsEmpty())
	{
		return CR_MAKE_ERROR("Server root folder cannot be empty");
	}

	if (destination.IsEmpty())
	{
		return CR_MAKE_ERROR("Backup destination folder cannot be empty");
	}

	const String collapsed_root = CollapseDotSegments(root);
	const String collapsed_dest = CollapseDotSegments(destination);

	if (MakePathKey(collapsed_dest.View()) == MakePathKey(collapsed_root.View()) ||
	    IsPathInsideFolder(collapsed_dest.View(), collapsed_root.View()))
	{
		return CR_MAKE_ERROR(
			"Backup destination {} cannot be the same as or inside the server root {}",
			destination,
			root);
	}

	Depot depot;
	CR_TRY(depot.Open(root, 1));

	ChunkStore store;
	CR_TRY(store.Open(GetServerChunksFolder(root).View(), 1));

	Result<BackupStats> stats = BackupServerRoot(depot, store, destination);
	store.Close();
	depot.Close();

	return stats;
}

} // namespace CR
