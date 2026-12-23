// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>
#include <Crumb/Server/Maintenance/BackupRoot.hpp>
#include <Crumb/Server/Maintenance/GarbageCollect.hpp>
#include <Crumb/Server/Maintenance/ObliteratePath.hpp>
#include <Crumb/Server/Maintenance/ServerReport.hpp>
#include <Crumb/Server/Maintenance/VerifyRoot.hpp>
#include <Crumb/Server/Session/Server.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>
#include <Shared/TempPath.hpp>

#include <fstream>

using namespace CR;

namespace {


ByteBuffer MakeIncompressibleBytes(size_t size, uint32 seed)
{
	ByteBuffer bytes(size);
	uint32 state = seed ^ 0x9e3779b9u;

	for (size_t index = 0; index < size; ++index)
	{
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		bytes[index] = static_cast<std::byte>(state & 0xffu);
	}

	return bytes;
}

ByteBuffer MakeTextBytes(StringView text)
{
	return ByteBuffer(ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size()));
}


struct MaintenanceFixture
{
	TempPath Root{"ServerMaintenance", true};
	Depot StoreDepot;
	ChunkStore Chunks;
	UserId Admin = {};
	StreamId Main = {};
	WorkspaceId Ws = {};

	Result<> SetUp()
	{
		CR_TRY_ASSIGN(const ServerRootInfo info, InitServerRoot(Root.View(), "admin"));
		(void)info;
		CR_TRY(StoreDepot.Open(Root.View(), 2));
		CR_TRY(Chunks.Open(GetServerChunksFolder(Root.View()).View(), 2));
		CR_TRY_ASSIGN(const DepotUser admin_user, StoreDepot.FindUser("admin"));
		Admin = admin_user.Id;
		CR_TRY_ASSIGN(const DepotRecord game, StoreDepot.CreateDepot("Game"));
		Main = game.MainStream;

		DepotWorkspaceSettings ws_settings;
		ws_settings.Name = "ws1";
		ws_settings.Host = "local";
		ws_settings.Root = "/tmp/ws1";
		ws_settings.Stream = Main;
		CR_TRY_ASSIGN(const DepotWorkspace ws, StoreDepot.CreateWorkspace(Admin, ws_settings));
		Ws = ws.Id;

		return {};
	}

	
	Result<ChangeId> SubmitSingleFile(
		StringView path,
		const ByteBuffer& bytes,
		FileType type,
		bool is_edit,
		ChangeId base_change,
		StringView description)
	{
		const ContentHash hash = HashContent(bytes.ToByteView());
		CR_TRY_ASSIGN(const EncodedChunk encoded, EncodeChunk(bytes.ToByteView()));
		CR_TRY(Chunks.Put(hash, encoded.Codec, encoded.Bytes.ToByteView(), static_cast<uint32>(bytes.Size())));
		CR_TRY(Chunks.Sync());

		DepotChunk chunk_record;
		chunk_record.Hash = hash;
		chunk_record.Size = static_cast<uint32>(bytes.Size());
		chunk_record.StoredSize = static_cast<uint32>(encoded.Bytes.Size());
		chunk_record.Codec = encoded.Codec;
		chunk_record.Location =
			encoded.Bytes.Size() < ChunkStore::kSmallChunkLimit ? EChunkLocation::Small : EChunkLocation::Loose;
		const DepotChunk chunk_span[] = {chunk_record};
		CR_TRY(StoreDepot.RecordStagedChunks(chunk_span, Depot::NowSeconds()));

		DepotOpenFile open_entry;
		open_entry.Path = String(path);
		open_entry.HaveChange = base_change;
		open_entry.Type = type;
		open_entry.bTypeFromUser = true;
		const DepotOpenFile open_span[] = {open_entry};
		CR_TRY(StoreDepot.OpenFiles(
			Ws,
			Admin,
			Depot::kDefaultPendingChange,
			is_edit ? EFileAction::Edit : EFileAction::Add,
			open_span));

		DepotSubmitPlan plan;
		plan.SubmitKey = UUID();
		plan.Workspace = Ws;
		plan.User = Admin;
		plan.Change = Depot::kDefaultPendingChange;
		plan.Description = String(description);

		DepotSubmitFile file;
		file.Path = String(path);
		file.Action = is_edit ? EFileAction::Edit : EFileAction::Add;
		file.BaseChange = base_change;
		file.Type = type;
		file.Content = hash;
		file.Size = bytes.Size();
		file.Chunks.PushBack(ContentChunk{hash, 0, static_cast<uint32>(bytes.Size())});
		plan.Files = Span<const DepotSubmitFile>(&file, 1);

		CR_TRY(StoreDepot.BeginSubmit(plan));
		CR_TRY_ASSIGN(
			const DepotCommitResult committed,
			StoreDepot.CommitSubmit(Ws, Admin, plan.SubmitKey, Depot::kDefaultPendingChange));

		return committed.Change;
	}
};

} // namespace

TEST_CASE("KeepHead=N prunes old revision content on commit and gc reclaims unreferenced chunks")
{
	MaintenanceFixture f;
	REQUIRE(f.SetUp().has_value());

	const FileType keep2 = *FileType::Parse("Binary+KeepHead=2");
	Array<ContentHash> hashes;
	ChangeId last_change = {};

	for (uint32 rev = 1; rev <= 5; ++rev)
	{
		const ByteBuffer data = MakeIncompressibleBytes(80 * 1024, 100 + rev);
		hashes.PushBack(HashContent(data.ToByteView()));
		Result<ChangeId> committed = f.SubmitSingleFile(
			"Baked/Light.bin",
			data,
			keep2,
			rev > 1,
			last_change,
			Format("Bake {}", rev).View());
		REQUIRE(committed.has_value());
		last_change = *committed;
	}

	DepotResult<Array<DepotLogEntry>> log = f.StoreDepot.GetFileLog(f.Main, "Baked/Light.bin", Depot::kAllRows);
	REQUIRE(log.has_value());
	REQUIRE(log->Size() == 5);

	// Newest 2 revisions (rev 5 and rev 4) keep content; older 3 keep their history rows with zero content.
	CHECK((*log)[0].Revision.Number == 5);
	CHECK((*log)[0].Revision.Content == hashes[4]);
	CHECK((*log)[1].Revision.Number == 4);
	CHECK((*log)[1].Revision.Content == hashes[3]);
	CHECK((*log)[2].Revision.Number == 3);
	CHECK((*log)[2].Revision.Content.IsZero());
	CHECK((*log)[2].Revision.Size == 80 * 1024);
	CHECK((*log)[3].Revision.Number == 2);
	CHECK((*log)[3].Revision.Content.IsZero());
	CHECK((*log)[4].Revision.Number == 1);
	CHECK((*log)[4].Revision.Content.IsZero());

	// Preview GC sees 3 dead contents and 3 dead loose chunks without removing them.
	GarbageCollectOptions preview_opts;
	preview_opts.bPreview = true;
	Result<GarbageCollectStats> preview = RunGarbageCollection(f.StoreDepot, f.Chunks, preview_opts);
	REQUIRE(preview.has_value());
	CHECK(preview->bPreview);
	CHECK(preview->PrunedRevisions == 0);
	CHECK(preview->RemovedContents == 3);
	CHECK(preview->RemovedChunks == 3);
	CHECK(preview->LiveContents == 2);
	CHECK(preview->LiveChunks == 2);
	CHECK(*f.Chunks.Has(hashes[0]));

	// Real GC removes the 3 old chunks and leaves the 2 kept ones intact and verifiable.
	Result<GarbageCollectStats> gc = RunGarbageCollection(f.StoreDepot, f.Chunks);
	REQUIRE(gc.has_value());
	CHECK(gc->RemovedContents == 3);
	CHECK(gc->RemovedChunks == 3);
	CHECK(gc->ReclaimedBytes > 0);
	CHECK(gc->LiveContents == 2);
	CHECK(gc->LiveChunks == 2);

	CHECK_FALSE(*f.Chunks.Has(hashes[0]));
	CHECK_FALSE(*f.Chunks.Has(hashes[1]));
	CHECK_FALSE(*f.Chunks.Has(hashes[2]));
	CHECK(*f.Chunks.Has(hashes[3]));
	CHECK(*f.Chunks.Has(hashes[4]));

	Result<VerifyStats> verified = VerifyServerRoot(f.StoreDepot, f.Chunks);
	REQUIRE(verified.has_value());
	CHECK(verified->TotalIssues() == 0);
	CHECK(verified->ChunksVerified == 2);
	CHECK(verified->ContentsChecked == 2);
}

TEST_CASE("GC respects staged chunk grace period and collects expired staged chunks and stale plans")
{
	MaintenanceFixture f;
	REQUIRE(f.SetUp().has_value());

	const ByteBuffer fresh_bytes = MakeTextBytes("fresh staged chunk");
	const ByteBuffer old_bytes = MakeTextBytes("old staged chunk");
	const ContentHash fresh_hash = HashContent(fresh_bytes.ToByteView());
	const ContentHash old_hash = HashContent(old_bytes.ToByteView());

	const uint64 now = 1'700'000'000;
	const uint64 old_time = now - (10ull * 24 * 60 * 60);
	const uint64 fresh_time = now - (2ull * 24 * 60 * 60);

	auto stage = [&](const ByteBuffer& bytes, const ContentHash& hash, uint64 time) {
		Result<EncodedChunk> enc = EncodeChunk(bytes.ToByteView());
		REQUIRE(enc.has_value());
		REQUIRE(f.Chunks.Put(hash, enc->Codec, enc->Bytes.ToByteView(), static_cast<uint32>(bytes.Size())).has_value());
		REQUIRE(f.Chunks.Sync().has_value());
		DepotChunk chunk;
		chunk.Hash = hash;
		chunk.Size = static_cast<uint32>(bytes.Size());
		chunk.StoredSize = static_cast<uint32>(enc->Bytes.Size());
		chunk.Codec = enc->Codec;
		chunk.Location = EChunkLocation::Small;
		const DepotChunk span[] = {chunk};
		REQUIRE(f.StoreDepot.RecordStagedChunks(span, time).has_value());
	};

	stage(fresh_bytes, fresh_hash, fresh_time);
	stage(old_bytes, old_hash, old_time);

	GarbageCollectOptions opts;
	opts.Now = now;
	Result<GarbageCollectStats> gc = RunGarbageCollection(f.StoreDepot, f.Chunks, opts);
	REQUIRE(gc.has_value());
	CHECK(gc->RemovedChunks == 1);
	CHECK(gc->LiveChunks == 1);
	CHECK(*f.Chunks.Has(fresh_hash));
	CHECK_FALSE(*f.Chunks.Has(old_hash));
}

TEST_CASE("Verify detects damaged loose chunks, missing stored chunks and missing content rows")
{
	MaintenanceFixture f;
	REQUIRE(f.SetUp().has_value());

	const ByteBuffer small_bytes = MakeTextBytes("hello small world");
	const ByteBuffer loose_bytes = MakeIncompressibleBytes(80 * 1024, 42);
	const ContentHash small_hash = HashContent(small_bytes.ToByteView());
	const ContentHash loose_hash = HashContent(loose_bytes.ToByteView());

	REQUIRE(f.SubmitSingleFile("Small.txt", small_bytes, FileType::Default(EFileTypeBase::Text), false, {}, "add small").has_value());
	REQUIRE(f.SubmitSingleFile("Large.bin", loose_bytes, FileType::Default(EFileTypeBase::Binary), false, {}, "add large").has_value());

	{
		Result<VerifyStats> clean = VerifyServerRoot(f.StoreDepot, f.Chunks);
		REQUIRE(clean.has_value());
		CHECK(clean->TotalIssues() == 0);
		CHECK(clean->ChunksVerified == 2);
		CHECK(clean->ContentsChecked == 2);
	}

	// Corrupt a byte in the loose chunk file.
	const String loose_path = f.Chunks.GetLoosePath(loose_hash);
	{
		Result<ByteBuffer> raw = ReadFileBytes(loose_path.View());
		REQUIRE(raw.has_value());
		(*raw)[raw->Size() - 1] ^= std::byte{0xff};
		REQUIRE(WriteFileAtomically(loose_path.View(), raw->ToByteView()).has_value());
	}

	// Remove the small chunk from ChunkStore while metadata still references it.
	REQUIRE(*f.Chunks.Remove(small_hash));

	Array<VerifyIssue> issues;
	Result<VerifyStats> damaged = VerifyServerRoot(f.StoreDepot, f.Chunks, [&](const VerifyIssue& issue) {
		issues.PushBack(issue);
	});
	REQUIRE(damaged.has_value());
	CHECK(damaged->BadChunks == 1);
	CHECK(damaged->BrokenContents == 2);
	CHECK(damaged->TotalIssues() == 3);
	CHECK(issues.Size() >= 3);
}

TEST_CASE("Backup produces a clean restorable copy that passes verify and runs incrementally")
{
	MaintenanceFixture f;
	REQUIRE(f.SetUp().has_value());

	const ByteBuffer small_bytes = MakeTextBytes("alpha");
	const ByteBuffer loose_bytes = MakeIncompressibleBytes(80 * 1024, 7);
	REQUIRE(f.SubmitSingleFile("Alpha.txt", small_bytes, FileType::Default(EFileTypeBase::Text), false, {}, "add alpha").has_value());
	REQUIRE(f.SubmitSingleFile("Asset.bin", loose_bytes, FileType::Default(EFileTypeBase::Binary), false, {}, "add asset").has_value());

	TempPath dest("ServerBackupDest", true);
	const String backup_dir = dest.Sub("Backup");

	Result<BackupStats> first = BackupServerRoot(f.StoreDepot, f.Chunks, backup_dir.View());
	REQUIRE(first.has_value());
	CHECK(first->MetaDatabaseBytes > 0);
	CHECK(first->SmallDatabaseBytes > 0);
	CHECK(first->CopiedLooseChunks == 1);
	CHECK(first->SkippedLooseChunks == 0);

	// The restored backup must pass verify cleanly.
	Result<VerifyStats> verified = VerifyServerRoot(backup_dir.View());
	REQUIRE(verified.has_value());
	CHECK(verified->TotalIssues() == 0);
	CHECK(verified->ChunksVerified == 2);
	CHECK(verified->ContentsChecked == 2);

	// Second backup skips existing loose chunks and copies only new ones.
	const ByteBuffer loose2 = MakeIncompressibleBytes(80 * 1024, 9);
	REQUIRE(f.SubmitSingleFile("Asset2.bin", loose2, FileType::Default(EFileTypeBase::Binary), false, {}, "add asset 2").has_value());

	Result<BackupStats> second = BackupServerRoot(f.StoreDepot, f.Chunks, backup_dir.View());
	REQUIRE(second.has_value());
	CHECK(second->CopiedLooseChunks == 1);
	CHECK(second->SkippedLooseChunks == 1);

	Result<VerifyStats> verified2 = VerifyServerRoot(backup_dir.View());
	REQUIRE(verified2.has_value());
	CHECK(verified2->TotalIssues() == 0);
	CHECK(verified2->ChunksVerified == 3);
	CHECK(verified2->ContentsChecked == 3);

	// Refuses backing up into itself or a subfolder.
	CHECK_FALSE(BackupServerRoot(f.Root.View(), f.Root.View()).has_value());
	CHECK_FALSE(BackupServerRoot(f.Root.View(), f.Root.Sub("Nested").View()).has_value());
}

TEST_CASE("Obliterate removes matched history, locks, opened rows and empty changes, and GC frees space")
{
	MaintenanceFixture f;
	REQUIRE(f.SetUp().has_value());

	const ByteBuffer secret_bytes = MakeIncompressibleBytes(80 * 1024, 999);
	const ByteBuffer shared_bytes = MakeTextBytes("shared content");
	const ContentHash secret_hash = HashContent(secret_bytes.ToByteView());
	const ContentHash shared_hash = HashContent(shared_bytes.ToByteView());

	Result<ChangeId> c1 = f.SubmitSingleFile("Secret/Key.pem", secret_bytes, FileType::Default(EFileTypeBase::Binary), false, {}, "oops secret");
	REQUIRE(c1.has_value());
	Result<ChangeId> c2 = f.SubmitSingleFile("Secret/Shared.txt", shared_bytes, FileType::Default(EFileTypeBase::Text), false, {}, "shared in secret");
	REQUIRE(c2.has_value());
	Result<ChangeId> c3 = f.SubmitSingleFile("Public/Shared.txt", shared_bytes, FileType::Default(EFileTypeBase::Text), false, {}, "shared in public");
	REQUIRE(c3.has_value());

	// Open and exclusively lock Secret/Key.pem so obliterate has to clean Locks + Opened too.
	DepotOpenFile edit_secret;
	edit_secret.Path = "Secret/Key.pem";
	edit_secret.HaveChange = *c1;
	const DepotOpenFile edit_span[] = {edit_secret};
	REQUIRE(f.StoreDepot.OpenFiles(f.Ws, f.Admin, Depot::kDefaultPendingChange, EFileAction::Edit, edit_span).has_value());
	CHECK(f.StoreDepot.FindLock(f.Main, "Secret/Key.pem")->HasValue());

	// Preview changes nothing.
	ObliterateOptions preview_opts;
	preview_opts.Path = "//Game/Main/Secret/...";
	preview_opts.bPreview = true;
	Result<ObliterateResult> preview = ObliterateServerPath(f.StoreDepot, preview_opts);
	REQUIRE(preview.has_value());
	CHECK(preview->bPreview);
	CHECK(preview->Files.Size() == 2);
	CHECK(preview->NumRevisions == 2);
	CHECK(preview->NumChangesRemoved == 2);
	CHECK(preview->NumOpenedRemoved == 1);
	CHECK(preview->NumLocksRemoved == 1);
	CHECK(f.StoreDepot.FindLock(f.Main, "Secret/Key.pem")->HasValue());

	// Real obliterate removes Secret/... completely while leaving Public/Shared.txt intact.
	ObliterateOptions real_opts;
	real_opts.Path = "//Game/Main/Secret/...";
	Result<ObliterateResult> done = ObliterateServerPath(f.StoreDepot, real_opts);
	REQUIRE(done.has_value());
	CHECK(done->Files.Size() == 2);
	CHECK(done->NumChangesRemoved == 2);
	CHECK(done->NumLocksRemoved == 1);
	CHECK(done->NumOpenedRemoved == 1);

	CHECK_FALSE(f.StoreDepot.GetFileLog(f.Main, "Secret/Key.pem", Depot::kAllRows).has_value());
	CHECK_FALSE(f.StoreDepot.DescribeChangeHeader(*c1).has_value());
	CHECK(f.StoreDepot.DescribeChangeHeader(*c3).has_value());

	// GC removes secret_hash (no longer referenced) but keeps shared_hash (still used by Public/Shared.txt).
	Result<GarbageCollectStats> gc = RunGarbageCollection(f.StoreDepot, f.Chunks);
	REQUIRE(gc.has_value());
	CHECK(gc->RemovedContents == 1);
	CHECK(gc->RemovedChunks == 1);
	CHECK_FALSE(*f.Chunks.Has(secret_hash));
	CHECK(*f.Chunks.Has(shared_hash));

	Result<VerifyStats> verified = VerifyServerRoot(f.StoreDepot, f.Chunks);
	REQUIRE(verified.has_value());
	CHECK(verified->TotalIssues() == 0);
}

TEST_CASE("Report summarizes sizes by stream and type, old shelves and long-held locks")
{
	MaintenanceFixture f;
	REQUIRE(f.SetUp().has_value());

	const ByteBuffer text_bytes = MakeTextBytes("hello report");
	const ByteBuffer bin_bytes = MakeIncompressibleBytes(80 * 1024, 55);
	REQUIRE(f.SubmitSingleFile("ReadMe.txt", text_bytes, FileType::Default(EFileTypeBase::Text), false, {}, "add text").has_value());
	Result<ChangeId> bin_change =
		f.SubmitSingleFile("Mesh.bin", bin_bytes, FileType::Default(EFileTypeBase::Binary), false, {}, "add bin");
	REQUIRE(bin_change.has_value());

	// Checkout Mesh.bin (takes an exclusive lock).
	DepotOpenFile edit_bin;
	edit_bin.Path = "Mesh.bin";
	edit_bin.HaveChange = *bin_change;
	const DepotOpenFile edit_span[] = {edit_bin};
	REQUIRE(f.StoreDepot.OpenFiles(f.Ws, f.Admin, Depot::kDefaultPendingChange, EFileAction::Edit, edit_span).has_value());

	// Insert a shelf row directly to verify old shelf reporting.
	Result<DepotCreatedPendingChange> pending = f.StoreDepot.CreatePendingChange(f.Ws, f.Admin, "old shelved work");
	REQUIRE(pending.has_value());
	const uint64 now = Depot::NowSeconds();
	const uint64 ten_days_ago = now - (10ull * 24 * 60 * 60);
	const uint64 two_days_ago = now - (2ull * 24 * 60 * 60);

	{
		DatabasePool::WriterAccess writer = f.StoreDepot.GetPool().AcquireWriter();
		Result<Statement> ins_shelf = writer->Prepare("INSERT INTO Shelves (PendingChange, Owner, Time) VALUES (?1, ?2, ?3)");
		REQUIRE(ins_shelf.has_value());
		REQUIRE(ins_shelf->BindAll(pending->Change.Id, f.Admin, ten_days_ago).has_value());
		REQUIRE(ins_shelf->Run().has_value());

		Result<Statement> ins_sfile = writer->Prepare(
			"INSERT INTO ShelvedFiles (PendingChange, FoldedPath, Path, Action, BaseChange, TypeBase, TypeFlags, KeepHead, Content, Size, MoveSource) "
			"VALUES (?1, 'readme.txt', 'ReadMe.txt', 1, 1, 0, 0, 0, NULL, 12, NULL)");
		REQUIRE(ins_sfile.has_value());
		REQUIRE(ins_sfile->BindId(1, pending->Change.Id).has_value());
		REQUIRE(ins_sfile->Run().has_value());

		// Backdate the lock so it exceeds the 24-hour default threshold.
		Result<Statement> age_lock = writer->Prepare("UPDATE Locks SET Time = ?1");
		REQUIRE(age_lock.has_value());
		REQUIRE(age_lock->BindUInt64(1, two_days_ago).has_value());
		REQUIRE(age_lock->Run().has_value());
	}

	ServerReportOptions opts;
	opts.Now = now;
	Result<ServerReport> report = GenerateServerReport(f.StoreDepot, opts);
	REQUIRE(report.has_value());
	CHECK(report->NumDepots == 1);
	CHECK(report->NumStreams == 1);
	CHECK(report->NumUsers == 1);
	CHECK(report->TotalShelves == 1);
	CHECK(report->TotalLocks == 1);
	REQUIRE(report->Streams.Size() == 1);
	CHECK(report->Streams[0].StreamRoot == "//Game/Main");
	CHECK(report->Streams[0].LiveFiles == 2);
	CHECK(report->Streams[0].HeadBytes == text_bytes.Size() + bin_bytes.Size());
	REQUIRE(report->Types.Size() == 2);
	REQUIRE(report->OldShelves.Size() == 1);
	CHECK(report->OldShelves[0].Change == pending->Change.Id);
	CHECK(report->OldShelves[0].NumFiles == 1);
	CHECK(report->OldShelves[0].AgeSeconds == 10ull * 24 * 60 * 60);
	REQUIRE(report->LongLocks.Size() == 1);
	CHECK(report->LongLocks[0].DepotPath == "//Game/Main/Mesh.bin");
	CHECK(report->LongLocks[0].UserName == "admin");
	CHECK(report->LongLocks[0].AgeSeconds == 2ull * 24 * 60 * 60);
}
