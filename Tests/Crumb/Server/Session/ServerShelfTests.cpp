// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Depot/Permissions.hpp>
#include <Crumb/Common/Protocol/ShelfMessages.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>

using namespace CR;

namespace {

template <typename T>
EErrorCode CodeOf(const Result<T, RemoteError>& result)
{
	return result.has_value() ? EErrorCode::None : result.error().Code();
}

Array<String> Paths(std::initializer_list<const char*> paths)
{
	Array<String> out;

	for (const char* path : paths)
	{
		out.PushBack(String(path));
	}

	return out;
}

Result<CommitSubmitResponse, RemoteError> SubmitAdds(
	SessionTestClient& client,
	const Array<String>& paths,
	Span<const SessionTestContent* const> contents,
	FileType type = FileType{})
{
	CR_TRY_ASSIGN(const OpenFilesResponse opened, client.OpenFiles(EFileAction::Add, paths, {}, kDefaultPendingChange, type));
	SubmitPlan plan;
	plan.SubmitKey = UUID();
	plan.Description = "Adds";

	for (size_t index = 0; index < opened.Files.Size(); ++index)
	{
		plan.Files.PushBack(MakeSessionSubmitFile(opened.Files[index], contents[index]));
	}

	return client.BeginAndCommit(plan, contents);
}

Result<uint32, RemoteError> UploadContent(SessionTestClient& client, const SessionTestContent& content)
{
	Array<ContentHash> hashes;
	hashes.Reserve(content.Content.Chunks.Size());

	for (const ContentChunk& chunk : content.Content.Chunks)
	{
		hashes.PushBack(chunk.Hash);
	}

	return client.PutMissing(content, Span<const ContentHash>(hashes.Data(), hashes.Size()));
}

Result<ShelveFilesResult, RemoteError> SendShelve(SessionTestClient& client, const ShelvePlan& plan)
{
	const uint64 request_id = 9000 + static_cast<uint64>(plan.Change);
	Result<> sent = SendShelveFiles(client.Stream(), request_id, plan);

	if (!sent.has_value())
	{
		return RemoteError(std::move(sent.error()));
	}

	return ReceiveShelveFilesResponse(client.Stream(), request_id);
}

Result<PendingChangeId, RemoteError> MakePendingChange(SessionTestClient& client, StringView description)
{
	CreatePendingChangeRequest req;
	req.CreateKey = UUID();
	req.Description = description;
	CR_TRY_ASSIGN(const CreatePendingChangeResponse resp, client.Call<CreatePendingChangeResponse>(req));

	return resp.Change.Change;
}

Result<> ApplyPermissions(const SessionTestServer& server, const PermissionsTable& table)
{
	Depot depot;
	CR_TRY(depot.Open(server.Root.Path(), 1));
	DepotResult<> set = depot.SetPermissions(table);

	if (!set.has_value())
	{
		return Error(std::move(set.error()));
	}

	return {};
}

} // namespace

TEST_CASE("ServerShelf: forged FileType on ShelveFiles is refused")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());

	SessionTestClient admin;
	REQUIRE(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(admin.CreateWorkspace("ws1").has_value());
	REQUIRE(admin.UseWorkspace("ws1").has_value());

	const SessionTestContent bin_v1 = MakeSessionContent(SessionTextBytes("bin-v1"));
	const SessionTestContent bin_v2 = MakeSessionContent(SessionTextBytes("bin-v2"));
	const SessionTestContent* add_contents[] = {&bin_v1};
	REQUIRE(SubmitAdds(admin, Paths({"Art/Hero.bin"}), add_contents, FileType::Default(EFileTypeBase::Binary)).has_value());

	const Result<PendingChangeId, RemoteError> pc = MakePendingChange(admin, "Forged type shelf");
	REQUIRE(pc.has_value());
	const Result<OpenFilesResponse, RemoteError> opened = admin.OpenFiles(EFileAction::Edit, Paths({"Art/Hero.bin"}), ChangeId(1), *pc);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Files.Size() == 1);
	REQUIRE(opened->Files[0].Type.HasFlag(EFileTypeFlags::Exclusive));

	REQUIRE(UploadContent(admin, bin_v2).has_value());

	ShelvePlan forged;
	forged.Change = *pc;
	SubmitFile forged_file = MakeSessionSubmitFile(opened->Files[0], &bin_v2);
	forged_file.Record.Type = FileType::Default(EFileTypeBase::Text);
	forged.Files.PushBack(std::move(forged_file));

	CHECK(CodeOf(SendShelve(admin, forged)) == EErrorCode::InvalidArgument);
}

TEST_CASE("ServerShelf: permissions filter ListShelves, hide MoveSource/MoveTarget in DescribeShelf, gate SubmitShelf and DeleteShelf")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	const Result<String> bob_token = server.AddUser("bob");
	REQUIRE(bob_token.has_value());

	SessionTestClient admin;
	REQUIRE(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(admin.CreateWorkspace("ws1").has_value());
	REQUIRE(admin.UseWorkspace("ws1").has_value());

	SessionTestClient bob;
	REQUIRE(bob.ConnectAndLogin(server.Port(), bob_token->View()).has_value());
	REQUIRE(bob.CreateWorkspace("ws2").has_value());
	REQUIRE(bob.UseWorkspace("ws2").has_value());

	const SessionTestContent pub_v1 = MakeSessionContent(SessionTextBytes("pub-v1"));
	const SessionTestContent sec_v1 = MakeSessionContent(SessionTextBytes("sec-v1"));
	const SessionTestContent moved_v2 = MakeSessionContent(SessionTextBytes("moved-v2"));
	const SessionTestContent sec_v2 = MakeSessionContent(SessionTextBytes("sec-v2"));
	const SessionTestContent* init_contents[] = {&pub_v1, &sec_v1};
	REQUIRE(SubmitAdds(admin, Paths({"Public/A.txt", "Secret/S.txt"}), init_contents, FileType::Default(EFileTypeBase::Text)).has_value());

	// Shelf 1 (admin): moves Secret/S.txt -> Public/Moved.txt.
	const Result<PendingChangeId, RemoteError> pc1 = MakePendingChange(admin, "Cross-boundary move");
	REQUIRE(pc1.has_value());
	MoveFilesRequest move_req;
	move_req.Change = *pc1;
	MoveFileEntry move_entry;
	move_entry.SourcePath = "Secret/S.txt";
	move_entry.TargetPath = "Public/Moved.txt";
	move_entry.SourceBaseChange = ChangeId(1);
	move_entry.Type = FileType::Default(EFileTypeBase::Text);
	move_req.Files.PushBack(move_entry);
	const Result<MoveFilesResponse, RemoteError> moved = admin.Call<MoveFilesResponse>(move_req);
	REQUIRE(moved.has_value());
	REQUIRE(moved->Files.Size() == 1);

	REQUIRE(UploadContent(admin, moved_v2).has_value());

	ShelvePlan plan1;
	plan1.Change = *pc1;
	plan1.Files.PushBack(MakeSessionSubmitFile(moved->Files[0].Source, nullptr));
	plan1.Files.PushBack(MakeSessionSubmitFile(moved->Files[0].Target, &moved_v2));
	const Result<ShelveFilesResult, RemoteError> sh1 = SendShelve(admin, plan1);
	REQUIRE(sh1.has_value());
	REQUIRE(sh1->bStored);

	// Shelf 2 (admin): only touches Secret/Hidden.txt (added).
	const Result<PendingChangeId, RemoteError> pc2 = MakePendingChange(admin, "Secret only");
	REQUIRE(pc2.has_value());
	const Result<OpenFilesResponse, RemoteError> add_sec =
		admin.OpenFiles(EFileAction::Add, Paths({"Secret/Hidden.txt"}), {}, *pc2, FileType::Default(EFileTypeBase::Text));
	REQUIRE(add_sec.has_value());
	REQUIRE(UploadContent(admin, sec_v2).has_value());

	ShelvePlan plan2;
	plan2.Change = *pc2;
	plan2.Files.PushBack(MakeSessionSubmitFile(add_sec->Files[0], &sec_v2));
	const Result<ShelveFilesResult, RemoteError> sh2 = SendShelve(admin, plan2);
	REQUIRE(sh2.has_value());
	REQUIRE(sh2->bStored);

	// Restrict bob: Read on //Game/Main/Public/..., None on //Game/Main/Secret/...
	PermissionsTable perms;
	REQUIRE(perms.AddRow("admin", false, EPermissionLevel::Admin, "//...").has_value());
	REQUIRE(perms.AddRow("bob", false, EPermissionLevel::Read, "//Game/Main/Public/...").has_value());
	REQUIRE(perms.AddRow("bob", false, EPermissionLevel::None, "//Game/Main/Secret/...").has_value());
	REQUIRE(ApplyPermissions(server, perms).has_value());

	// ListShelves as bob: sees only pc1 (with 1 visible file), NOT pc2.
	const Result<Array<ListShelvesResponse>, RemoteError> listed = bob.CallStream<ListShelvesResponse>(ListShelvesRequest{});
	REQUIRE(listed.has_value());
	Array<ShelfRecord> visible_shelves;

	for (const ListShelvesResponse& frame : *listed)
	{
		for (const ShelfRecord& s : frame.Shelves)
		{
			visible_shelves.PushBack(s);
		}
	}

	REQUIRE(visible_shelves.Size() == 1);
	CHECK(visible_shelves[0].Change == *pc1);
	CHECK(visible_shelves[0].FileCount == 1);

	// DescribeShelf pc1 as bob: sees Public/Moved.txt, but MoveSource (Secret/S.txt) is stripped!
	DescribeShelfRequest desc1;
	desc1.Change = *pc1;
	const Result<Array<DescribeShelfResponse>, RemoteError> desc1_frames = bob.CallStream<DescribeShelfResponse>(desc1);
	REQUIRE(desc1_frames.has_value());
	Array<ShelvedFileRecord> desc1_files;

	for (const DescribeShelfResponse& frame : *desc1_frames)
	{
		for (const ShelvedFileRecord& f : frame.Files)
		{
			desc1_files.PushBack(f);
		}
	}

	REQUIRE(desc1_files.Size() == 1);
	CHECK(desc1_files[0].StreamPath == "Public/Moved.txt");
	CHECK(desc1_files[0].MoveSource.IsEmpty());

	// DescribeShelf pc2 as bob -> PermissionDenied.
	DescribeShelfRequest desc2;
	desc2.Change = *pc2;
	CHECK(CodeOf(bob.CallStream<DescribeShelfResponse>(desc2)) == EErrorCode::PermissionDenied);

	// SubmitShelf pc1 as bob -> PermissionDenied (bob only has Read on Public and None on Secret).
	SubmitShelfRequest sub_req;
	sub_req.SubmitKey = UUID();
	sub_req.Change = *pc1;
	CHECK(CodeOf(bob.Call<SubmitShelfResponse>(sub_req)) == EErrorCode::PermissionDenied);

	// DeleteShelf pc1 as bob -> PermissionDenied (bob is not owner or admin).
	DeleteShelfRequest del_req;
	del_req.Change = *pc1;
	CHECK(CodeOf(bob.Call<DeleteShelfResponse>(del_req)) == EErrorCode::PermissionDenied);

	// Give bob Write on Public, let bob create a shelf, and verify admin can delete bob's shelf.
	PermissionsTable perms2;
	REQUIRE(perms2.AddRow("admin", false, EPermissionLevel::Admin, "//...").has_value());
	REQUIRE(perms2.AddRow("bob", false, EPermissionLevel::Write, "//Game/Main/Public/...").has_value());
	REQUIRE(ApplyPermissions(server, perms2).has_value());

	const Result<PendingChangeId, RemoteError> bob_pc = MakePendingChange(bob, "Bob shelf");
	REQUIRE(bob_pc.has_value());
	const Result<OpenFilesResponse, RemoteError> bob_add =
		bob.OpenFiles(EFileAction::Add, Paths({"Public/Bob.txt"}), {}, *bob_pc, FileType::Default(EFileTypeBase::Text));
	REQUIRE(bob_add.has_value());
	const SessionTestContent bob_bytes = MakeSessionContent(SessionTextBytes("bob-data"));
	REQUIRE(UploadContent(bob, bob_bytes).has_value());

	ShelvePlan bob_plan;
	bob_plan.Change = *bob_pc;
	bob_plan.Files.PushBack(MakeSessionSubmitFile(bob_add->Files[0], &bob_bytes));
	const Result<ShelveFilesResult, RemoteError> bob_sh = SendShelve(bob, bob_plan);
	REQUIRE(bob_sh.has_value());
	REQUIRE(bob_sh->bStored);

	DeleteShelfRequest admin_del;
	admin_del.Change = *bob_pc;
	const Result<DeleteShelfResponse, RemoteError> admin_del_res = admin.Call<DeleteShelfResponse>(admin_del);
	REQUIRE(admin_del_res.has_value());
	CHECK(admin_del_res->bDeleted);
}

TEST_CASE("ServerShelf: UnshelveFiles enforces HeadType Exclusive, truncates long RefusalDetail, and SubmitShelf refuses half-move opened conflict")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());

	SessionTestClient admin;
	REQUIRE(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(admin.CreateWorkspace("ws1").has_value());
	REQUIRE(admin.UseWorkspace("ws1").has_value());

	SessionTestClient ws2;
	REQUIRE(ws2.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(ws2.CreateWorkspace("ws2").has_value());
	REQUIRE(ws2.UseWorkspace("ws2").has_value());

	// 1. File starts as Text at change 1, shelved as Text in ws1, then changed to Binary+Exclusive at change 2.
	const SessionTestContent v1 = MakeSessionContent(SessionTextBytes("text-v1"));
	const SessionTestContent v_shelf = MakeSessionContent(SessionTextBytes("text-shelf"));
	const SessionTestContent v2 = MakeSessionContent(SessionTextBytes("bin-v2"));
	const SessionTestContent* c1[] = {&v1};
	REQUIRE(SubmitAdds(admin, Paths({"Config/Data.cfg"}), c1, FileType::Default(EFileTypeBase::Text)).has_value());

	const Result<PendingChangeId, RemoteError> pc = MakePendingChange(admin, "Text shelf before Exclusive");
	REQUIRE(pc.has_value());
	const Result<OpenFilesResponse, RemoteError> ed1 =
		admin.OpenFiles(EFileAction::Edit, Paths({"Config/Data.cfg"}), ChangeId(1), *pc);
	REQUIRE(ed1.has_value());
	REQUIRE(UploadContent(admin, v_shelf).has_value());
	ShelvePlan sh_plan;
	sh_plan.Change = *pc;
	sh_plan.Files.PushBack(MakeSessionSubmitFile(ed1->Files[0], &v_shelf));
	REQUIRE(SendShelve(admin, sh_plan).has_value());

	// ws2 edits Config/Data.cfg and changes its type to Binary+Exclusive at change 2.
	const Result<OpenFilesResponse, RemoteError> ed2 =
		ws2.OpenFiles(EFileAction::Edit, Paths({"Config/Data.cfg"}), ChangeId(1), kDefaultPendingChange, FileType::Default(EFileTypeBase::Binary));
	REQUIRE(ed2.has_value());
	SubmitPlan sub2;
	sub2.SubmitKey = UUID();
	sub2.Description = "Make Exclusive";
	sub2.Files.PushBack(MakeSessionSubmitFile(ed2->Files[0], &v2));
	const SessionTestContent* up2[] = {&v2};
	REQUIRE(ws2.BeginAndCommit(sub2, up2).has_value());

	// Unshelve into ws2 without -Force -> refused as OutOfDate because HeadType is now Exclusive!
	UnshelveFilesRequest unshelve_req;
	unshelve_req.ShelfChange = *pc;
	unshelve_req.Files.PushBack(UnshelveFileEntry{String("Config/Data.cfg"), ChangeId(2)});
	const Result<UnshelveFilesResponse, RemoteError> refused = ws2.Call<UnshelveFilesResponse>(unshelve_req);
	REQUIRE(refused.has_value());
	REQUIRE(refused->Files.Size() == 1);
	CHECK(refused->Files[0].Outcome == EUnshelveOutcome::Refused);
	CHECK(refused->Files[0].Opened.Refusal == EErrorCode::OutOfDate);

	// 2. Long path (>1024 bytes) refusal truncates RefusalDetail so wire decoding succeeds.
	String long_dir;

	for (int i = 0; i < 60; ++i)
	{
		long_dir.Append("LongFolderNameSegment/");
	}

	const String long_path = Format("{}File.txt", long_dir);
	REQUIRE(long_path.Size() > kMaxUnshelveRefusalDetailSize);

	const Result<PendingChangeId, RemoteError> long_pc = MakePendingChange(admin, "Long path shelf");
	REQUIRE(long_pc.has_value());
	const Result<OpenFilesResponse, RemoteError> long_add =
		admin.OpenFiles(EFileAction::Add, Paths({long_path.View().Data()}), {}, *long_pc, FileType::Default(EFileTypeBase::Text));
	REQUIRE(long_add.has_value());
	ShelvePlan long_plan;
	long_plan.Change = *long_pc;
	long_plan.Files.PushBack(MakeSessionSubmitFile(long_add->Files[0], &v1));
	REQUIRE(UploadContent(admin, v1).has_value());
	REQUIRE(SendShelve(admin, long_plan).has_value());

	// Unshelve back into ws1 where long_path is already opened -> Refused, response must decode cleanly!
	UnshelveFilesRequest long_unshelve;
	long_unshelve.ShelfChange = *long_pc;
	long_unshelve.Files.PushBack(UnshelveFileEntry{long_path, ChangeId(0)});
	const Result<UnshelveFilesResponse, RemoteError> long_resp = admin.Call<UnshelveFilesResponse>(long_unshelve);
	REQUIRE(long_resp.has_value());
	REQUIRE(long_resp->Files.Size() == 1);
	CHECK(long_resp->Files[0].Outcome == EUnshelveOutcome::Refused);
	CHECK(long_resp->Files[0].RefusalDetail.Size() <= kMaxUnshelveRefusalDetailSize);

	// 3. SubmitShelf refuses InUse when the workspace moved a shelved file in the same pending change without reshelving.
	const SessionTestContent m_v1 = MakeSessionContent(SessionTextBytes("m-v1"));
	const SessionTestContent m_v2 = MakeSessionContent(SessionTextBytes("m-v2"));
	const SessionTestContent* cm1[] = {&m_v1};
	REQUIRE(SubmitAdds(admin, Paths({"Move/Orig.txt"}), cm1, FileType::Default(EFileTypeBase::Text)).has_value());

	const Result<PendingChangeId, RemoteError> move_pc = MakePendingChange(admin, "Shelf then move locally");
	REQUIRE(move_pc.has_value());
	const Result<OpenFilesResponse, RemoteError> ed_m =
		admin.OpenFiles(EFileAction::Edit, Paths({"Move/Orig.txt"}), ChangeId(3), *move_pc);
	REQUIRE(ed_m.has_value());
	REQUIRE(UploadContent(admin, m_v2).has_value());
	ShelvePlan m_plan;
	m_plan.Change = *move_pc;
	m_plan.Files.PushBack(MakeSessionSubmitFile(ed_m->Files[0], &m_v2));
	REQUIRE(SendShelve(admin, m_plan).has_value());

	MoveFilesRequest mv_local;
	mv_local.Change = *move_pc;
	MoveFileEntry mv_e;
	mv_e.SourcePath = "Move/Orig.txt";
	mv_e.TargetPath = "Move/Renamed.txt";
	mv_e.SourceBaseChange = ChangeId(3);
	mv_e.Type = FileType::Default(EFileTypeBase::Text);
	mv_local.Files.PushBack(mv_e);
	REQUIRE(admin.Call<MoveFilesResponse>(mv_local).has_value());

	SubmitShelfRequest sub_conflict;
	sub_conflict.SubmitKey = UUID();
	sub_conflict.Change = *move_pc;
	CHECK(CodeOf(admin.Call<SubmitShelfResponse>(sub_conflict)) == EErrorCode::InUse);
}
