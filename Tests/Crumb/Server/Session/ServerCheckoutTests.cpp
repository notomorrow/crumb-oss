// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Server/Session/SessionTestClient.hpp>

using namespace CR;

namespace {

template <typename T>
EErrorCode CodeOf(const Result<T, RemoteError>& result)
{
	return result.has_value() ? EErrorCode::None : result.error().Code();
}


template <typename T>
Array<String> PathsOf(const Result<T, RemoteError>& result)
{
	return result.has_value() ? Array<String>() : result.error().Paths();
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

Array<String> OnePath(const char* path)
{
	return Paths({path});
}


struct TwoUserFixture
{
	SessionTestServer Server;
	SessionTestClient Admin;
	SessionTestClient Bob;
	String BobToken;

	Result<> SetUp()
	{
		CR_TRY(Server.Start());
		CR_TRY_ASSIGN(BobToken, Server.AddUser("bob"));
		CR_TRY(Admin.ConnectAndLogin(Server.Port(), Server.Info.AdminToken.View()));
		CR_TRY(Admin.CreateWorkspace("ws1"));
		CR_TRY(Admin.UseWorkspace("ws1"));
		CR_TRY(Bob.ConnectAndLogin(Server.Port(), BobToken.View()));
		CR_TRY(Bob.CreateWorkspace("ws2"));
		CR_TRY(Bob.UseWorkspace("ws2"));

		return {};
	}
};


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


SubmitPlan MakePlan(
	std::initializer_list<const OpenedRecord*> records,
	std::initializer_list<const SessionTestContent*> contents,
	PendingChangeId change = kDefaultPendingChange)
{
	SubmitPlan plan;
	plan.SubmitKey = UUID();
	plan.Change = change;
	plan.Description = "Checkout test";
	const SessionTestContent* const* content = contents.begin();

	for (const OpenedRecord* record : records)
	{
		plan.Files.PushBack(MakeSessionSubmitFile(*record, *content));
		++content;
	}

	return plan;
}


Array<const SessionTestContent*> Uploads(std::initializer_list<const SessionTestContent*> contents)
{
	Array<const SessionTestContent*> out;

	for (const SessionTestContent* content : contents)
	{
		if (content != nullptr)
		{
			out.PushBack(content);
		}
	}

	return out;
}


Result<Array<OpenedRecord>, RemoteError> ListOpened(SessionTestClient& client, bool all_workspaces = false)
{
	ListOpenedRequest list;
	list.bAllWorkspaces = all_workspaces;
	CR_TRY_ASSIGN(const Array<ListOpenedResponse> frames, client.CallStream<ListOpenedResponse>(list));
	Array<OpenedRecord> records;

	for (const ListOpenedResponse& frame : frames)
	{
		for (const OpenedRecord& record : frame.Files)
		{
			records.PushBack(record);
		}
	}

	return records;
}


Result<Array<FileRecord>, RemoteError> ListHead(SessionTestClient& client)
{
	ListFilesRequest list;
	list.Stream = "//Game/Main";
	CR_TRY_ASSIGN(const Array<ListFilesResponse> frames, client.CallStream<ListFilesResponse>(list));
	Array<FileRecord> files;

	for (const ListFilesResponse& frame : frames)
	{
		for (const FileRecord& file : frame.Files)
		{
			files.PushBack(file);
		}
	}

	return files;
}


Result<Array<RevisionRecord>, RemoteError> FileHistory(SessionTestClient& client, StringView path)
{
	FileLogRequest log;
	log.Stream = "//Game/Main";
	log.StreamPath = path;
	CR_TRY_ASSIGN(const Array<FileLogResponse> frames, client.CallStream<FileLogResponse>(log));
	Array<RevisionRecord> revisions;

	for (const FileLogResponse& frame : frames)
	{
		for (const RevisionRecord& revision : frame.Revisions)
		{
			revisions.PushBack(revision);
		}
	}

	return revisions;
}

template <typename TResponse, typename TRequest>
Result<Array<OpenedRecord>, RemoteError> CallOpenedStream(SessionTestClient& client, const TRequest& request)
{
	CR_TRY_ASSIGN(const Array<TResponse> frames, client.CallStream<TResponse>(request));
	Array<OpenedRecord> records;

	for (const TResponse& frame : frames)
	{
		for (const OpenedRecord& record : frame.Files)
		{
			records.PushBack(record);
		}
	}

	return records;
}

Result<Array<OpenedRecord>, RemoteError> Revert(SessionTestClient& client, const Array<String>& patterns)
{
	RevertFilesRequest revert;
	revert.Patterns = patterns;
	CR_TRY_ASSIGN(const Array<RevertFilesResponse> frames, client.CallStream<RevertFilesResponse>(revert));
	Array<OpenedRecord> records;

	for (const RevertFilesResponse& frame : frames)
	{
		for (const OpenedRecord& record : frame.Reverted)
		{
			records.PushBack(record);
		}
	}

	return records;
}


struct UnlockAnswer
{
	Array<OpenedRecord> Unlocked;
	Array<OpenedRecord> Broken;
};

Result<UnlockAnswer, RemoteError> Unlock(SessionTestClient& client, const Array<String>& patterns, bool force)
{
	UnlockFilesRequest unlock;
	unlock.Patterns = patterns;
	unlock.bForce = force;
	CR_TRY_ASSIGN(const Array<UnlockFilesResponse> frames, client.CallStream<UnlockFilesResponse>(unlock));
	UnlockAnswer answer;

	for (const UnlockFilesResponse& frame : frames)
	{
		for (const OpenedRecord& record : frame.Unlocked)
		{
			answer.Unlocked.PushBack(record);
		}

		for (const OpenedRecord& record : frame.Broken)
		{
			answer.Broken.PushBack(record);
		}
	}

	return answer;
}

Result<MoveFilesResponse, RemoteError> Move(
	SessionTestClient& client,
	StringView source,
	StringView target,
	ChangeId base,
	PendingChangeId change = kDefaultPendingChange)
{
	MoveFilesRequest move;
	move.Change = change;
	MoveFileEntry& entry = move.Files.EmplaceBack();
	entry.SourcePath = source;
	entry.SourceBaseChange = base;
	entry.TargetPath = target;

	return client.Call<MoveFilesResponse>(move);
}

const FileType kExclusiveBinary = FileType::Default(EFileTypeBase::Binary);

} // namespace

TEST_CASE("Two users edit a text file: the second is out of date, schedules and records a resolve, then submits")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& first = fixture.Admin;
	SessionTestClient& second = fixture.Bob;

	const SessionTestContent original = MakeSessionContent(SessionTextBytes("one\ntwo\nthree\n"));
	const SessionTestContent theirs = MakeSessionContent(SessionTextBytes("ONE\ntwo\nthree\n"));
	const SessionTestContent merged = MakeSessionContent(SessionTextBytes("ONE\ntwo\nTHREE\n"));
	const Array<String> path = OnePath("Source/Shared.txt");
	const SessionTestContent* original_contents[] = {&original};
	REQUIRE(SubmitAdds(first, path, original_contents).has_value());

	Result<OpenFilesResponse, RemoteError> first_open = first.OpenFiles(EFileAction::Edit, path, ChangeId{1});
	Result<OpenFilesResponse, RemoteError> second_open = second.OpenFiles(EFileAction::Edit, path, ChangeId{1});
	REQUIRE(first_open.has_value());
	REQUIRE(second_open.has_value());
	REQUIRE(second_open->Files.Size() == 1);
	const OpenedRecord& opened = second_open->Files[0];
	CHECK(opened.Action == EFileAction::Edit);
	CHECK(opened.BaseChange == ChangeId{1});
	CHECK(opened.HeadChange == ChangeId{1});
	CHECK(opened.WorkspaceName == "ws2");
	CHECK(opened.UserName == "bob");
	CHECK(!opened.bLocked);
	CHECK(!opened.IsRefused());
	CHECK(second.OpenFiles(EFileAction::Edit, path, ChangeId{1}).has_value());

	const SubmitPlan first_plan = MakePlan({&first_open->Files[0]}, {&theirs});
	Result<CommitSubmitResponse, RemoteError> first_commit = first.BeginAndCommit(first_plan, Uploads({&theirs}));
	REQUIRE(first_commit.has_value());
	CHECK(first_commit->Change == ChangeId{2});

	const SubmitPlan stale_plan = MakePlan({&opened}, {&merged});
	Result<BeginSubmitResult, RemoteError> stale = second.BeginSubmit(stale_plan);
	CHECK(CodeOf(stale) == EErrorCode::OutOfDate);
	CHECK(PathsOf(stale) == path);

	ScheduleResolveRequest schedule;
	schedule.Files.EmplaceBack().StreamPath = path[0];
	schedule.Files[0].HaveChange = ChangeId{2};
	schedule.Files.EmplaceBack().StreamPath = "Not/Opened.txt";
	schedule.Files[1].HaveChange = ChangeId{1};
	Result<ScheduleResolveResponse, RemoteError> scheduled = second.Call<ScheduleResolveResponse>(schedule);
	REQUIRE(scheduled.has_value());
	REQUIRE(scheduled->Files.Size() == 1);
	CHECK(scheduled->Files[0].bNeedsResolve);
	CHECK(scheduled->Files[0].BaseChange == ChangeId{1});
	CHECK(scheduled->Files[0].HeadChange == ChangeId{2});
	CHECK(second.Call<ScheduleResolveResponse>(schedule).has_value());
	schedule.Files[0].HaveChange = ChangeId{99};
	CHECK(CodeOf(second.Call<ScheduleResolveResponse>(schedule)) == EErrorCode::NotFound);

	Result<BeginSubmitResult, RemoteError> unresolved = second.BeginSubmit(stale_plan);
	CHECK(CodeOf(unresolved) == EErrorCode::NeedsResolve);
	CHECK(PathsOf(unresolved) == path);

	RecordResolveRequest resolve;
	ResolveFileEntry& entry = resolve.Files.EmplaceBack();
	entry.StreamPath = path[0];
	entry.NewBase = ChangeId{2};
	entry.How = EResolveType::Merged;
	Result<RecordResolveResponse, RemoteError> resolved = second.Call<RecordResolveResponse>(resolve);
	REQUIRE(resolved.has_value());
	REQUIRE(resolved->Files.Size() == 1);
	CHECK(resolved->Files[0].BaseChange == ChangeId{2});
	CHECK(!resolved->Files[0].bNeedsResolve);
	CHECK(second.Call<RecordResolveResponse>(resolve).has_value());
	resolve.Files[0].StreamPath = "Not/Opened.txt";
	CHECK(CodeOf(second.Call<RecordResolveResponse>(resolve)) == EErrorCode::NotOpened);

	const SubmitPlan resolved_plan = MakePlan({&resolved->Files[0]}, {&merged});
	Result<CommitSubmitResponse, RemoteError> second_commit = second.BeginAndCommit(resolved_plan, Uploads({&merged}));
	REQUIRE(second_commit.has_value());
	CHECK(second_commit->Change == ChangeId{3});

	Result<Array<RevisionRecord>, RemoteError> history = FileHistory(first, path[0].View());
	REQUIRE(history.has_value());
	REQUIRE(history->Size() == 3);
	CHECK((*history)[0].Revision == 3);
	CHECK((*history)[0].Change == ChangeId{3});
	CHECK((*history)[0].Action == EFileAction::Edit);
	CHECK((*history)[0].ContentId == merged.Content.Id);
	CHECK((*history)[0].UserName == "bob");
	CHECK((*history)[1].Revision == 2);
	CHECK((*history)[1].ContentId == theirs.Content.Id);
	CHECK((*history)[2].Revision == 1);

	Result<Array<OpenedRecord>, RemoteError> left = ListOpened(first, true);
	REQUIRE(left.has_value());
	CHECK(left->IsEmpty());
}

TEST_CASE("An exclusive file is refused per file with its holder or its head, and its lock goes with revert and commit")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& admin = fixture.Admin;
	SessionTestClient& bob = fixture.Bob;

	const SessionTestContent level = MakeSessionContent(SessionTextBytes("level v1"));
	const SessionTestContent level_two = MakeSessionContent(SessionTextBytes("level v2"));
	const SessionTestContent notes = MakeSessionContent(SessionTextBytes("notes"));
	const SessionTestContent* level_contents[] = {&level};
	const SessionTestContent* notes_contents[] = {&notes};
	REQUIRE(SubmitAdds(admin, OnePath("Maps/Level.bin"), level_contents, kExclusiveBinary).has_value());
	REQUIRE(SubmitAdds(admin, OnePath("Notes.txt"), notes_contents).has_value());

	Result<OpenFilesResponse, RemoteError> held = admin.OpenFiles(EFileAction::Edit, OnePath("Maps/Level.bin"), ChangeId{1});
	REQUIRE(held.has_value());
	CHECK(held->Files[0].bLocked);
	CHECK(held->Files[0].Type.HasFlag(EFileTypeFlags::Exclusive));
	CHECK(held->Files[0].LockWorkspaceName == "ws1");

	Result<OpenFilesResponse, RemoteError> refused =
		bob.OpenFiles(EFileAction::Edit, Paths({"Maps/Level.bin", "Notes.txt"}), ChangeId{2});
	REQUIRE(refused.has_value());
	REQUIRE(refused->Files.Size() == 2);
	CHECK(refused->Files[0].Refusal == EErrorCode::LockedByOther);
	CHECK(refused->Files[0].StreamPath == "Maps/Level.bin");
	CHECK(refused->Files[0].LockWorkspaceName == "ws1");
	CHECK(refused->Files[0].LockUserName == "admin");
	CHECK(refused->Files[0].LockTime != 0);
	CHECK(!refused->Files[0].bLocked);
	CHECK(!refused->Files[1].IsRefused());
	CHECK(refused->Files[1].Action == EFileAction::Edit);

	Result<Array<OpenedRecord>, RemoteError> bob_opened = ListOpened(bob);
	REQUIRE(bob_opened.has_value());
	REQUIRE(bob_opened->Size() == 1);
	CHECK((*bob_opened)[0].StreamPath == "Notes.txt");

	Result<Array<OpenedRecord>, RemoteError> everyone = ListOpened(bob, true);
	REQUIRE(everyone.has_value());
	REQUIRE(everyone->Size() == 2);
	CHECK((*everyone)[0].StreamPath == "Maps/Level.bin");
	CHECK((*everyone)[0].WorkspaceName == "ws1");
	CHECK((*everyone)[0].bLocked);
	CHECK((*everyone)[0].LockUserName == "admin");
	CHECK((*everyone)[1].WorkspaceName == "ws2");

	Result<Array<OpenedRecord>, RemoteError> reverted = Revert(admin, OnePath("Maps/..."));
	REQUIRE(reverted.has_value());
	REQUIRE(reverted->Size() == 1);
	CHECK((*reverted)[0].Action == EFileAction::Edit);
	CHECK(Revert(admin, OnePath("Maps/...")).has_value());

	Result<OpenFilesResponse, RemoteError> taken = bob.OpenFiles(EFileAction::Edit, OnePath("Maps/Level.bin"), ChangeId{1});
	REQUIRE(taken.has_value());
	CHECK(taken->Files[0].bLocked);
	CHECK(taken->Files[0].LockWorkspaceName == "ws2");

	const SubmitPlan plan = MakePlan({&taken->Files[0]}, {&level_two});
	Result<CommitSubmitResponse, RemoteError> committed = bob.BeginAndCommit(plan, Uploads({&level_two}));
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{3});

	Result<OpenFilesResponse, RemoteError> behind = admin.OpenFiles(EFileAction::Edit, OnePath("Maps/Level.bin"), ChangeId{1});
	REQUIRE(behind.has_value());
	CHECK(behind->Files[0].Refusal == EErrorCode::OutOfDate);
	CHECK(behind->Files[0].HeadChange == ChangeId{3});
	Result<Array<OpenedRecord>, RemoteError> admin_opened = ListOpened(admin);
	REQUIRE(admin_opened.has_value());
	CHECK(admin_opened->IsEmpty());

	Result<OpenFilesResponse, RemoteError> current = admin.OpenFiles(EFileAction::Edit, OnePath("Maps/Level.bin"), ChangeId{3});
	REQUIRE(current.has_value());
	CHECK(!current->Files[0].IsRefused());
	CHECK(current->Files[0].bLocked);
}

TEST_CASE("Locks: lock and unlock a text file, a forced unlock by an admin breaks the open, and a stranger's is refused")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& admin = fixture.Admin;
	SessionTestClient& bob = fixture.Bob;
	Result<String> carol_token = fixture.Server.AddUser("carol");
	REQUIRE(carol_token.has_value());
	SessionTestClient carol;
	REQUIRE(carol.ConnectAndLogin(fixture.Server.Port(), carol_token->View()).has_value());
	REQUIRE(carol.CreateWorkspace("ws3").has_value());
	REQUIRE(carol.UseWorkspace("ws3").has_value());

	const SessionTestContent asset = MakeSessionContent(SessionTextBytes("asset"));
	const SessionTestContent asset_two = MakeSessionContent(SessionTextBytes("asset two"));
	const SessionTestContent script = MakeSessionContent(SessionTextBytes("script"));
	const SessionTestContent* asset_contents[] = {&asset};
	const SessionTestContent* script_contents[] = {&script};
	REQUIRE(SubmitAdds(admin, OnePath("Asset.bin"), asset_contents, kExclusiveBinary).has_value());
	REQUIRE(SubmitAdds(admin, OnePath("Script.txt"), script_contents).has_value());

	REQUIRE(bob.OpenFiles(EFileAction::Edit, OnePath("Script.txt"), ChangeId{2}).has_value());
	LockFilesRequest lock;
	lock.Patterns = OnePath("Script.txt");
	Result<Array<OpenedRecord>, RemoteError> locked = CallOpenedStream<LockFilesResponse>(bob, lock);
	REQUIRE(locked.has_value());
	REQUIRE(locked->Size() == 1);
	CHECK((*locked)[0].bLocked);
	CHECK(CallOpenedStream<LockFilesResponse>(bob, lock).has_value());

	Result<OpenFilesResponse, RemoteError> blocked = carol.OpenFiles(EFileAction::Edit, OnePath("Script.txt"), ChangeId{2});
	REQUIRE(blocked.has_value());
	CHECK(blocked->Files[0].Refusal == EErrorCode::LockedByOther);
	CHECK(blocked->Files[0].LockUserName == "bob");

	REQUIRE(bob.OpenFiles(EFileAction::Add, OnePath("New.txt")).has_value());
	lock.Patterns = OnePath("New.txt");
	Result<Array<OpenedRecord>, RemoteError> add_lock = CallOpenedStream<LockFilesResponse>(bob, lock);
	REQUIRE(add_lock.has_value());
	REQUIRE(add_lock->Size() == 1);
	CHECK((*add_lock)[0].Refusal == EErrorCode::NotFound);

	Result<UnlockAnswer, RemoteError> unlocked = Unlock(bob, OnePath("Script.txt"), false);
	REQUIRE(unlocked.has_value());
	REQUIRE(unlocked->Unlocked.Size() == 1);
	CHECK(!unlocked->Unlocked[0].bLocked);
	CHECK(unlocked->Broken.IsEmpty());
	CHECK(carol.OpenFiles(EFileAction::Edit, OnePath("Script.txt"), ChangeId{2}).has_value());

	Result<OpenFilesResponse, RemoteError> victim = bob.OpenFiles(EFileAction::Edit, OnePath("Asset.bin"), ChangeId{1});
	REQUIRE(victim.has_value());
	REQUIRE(victim->Files[0].bLocked);

	Result<UnlockAnswer, RemoteError> own_exclusive = Unlock(bob, OnePath("Asset.bin"), false);
	REQUIRE(own_exclusive.has_value());
	CHECK(own_exclusive->Unlocked.IsEmpty());

	Result<UnlockAnswer, RemoteError> skipped = Unlock(carol, OnePath("Asset.bin"), false);
	REQUIRE(skipped.has_value());
	CHECK(skipped->Unlocked.IsEmpty());
	CHECK(skipped->Broken.IsEmpty());

	Result<UnlockAnswer, RemoteError> stranger = Unlock(carol, OnePath("Asset.bin"), true);
	CHECK(CodeOf(stranger) == EErrorCode::PermissionDenied);
	CHECK(PathsOf(stranger) == OnePath("Asset.bin"));

	Result<UnlockAnswer, RemoteError> broken = Unlock(admin, OnePath("Asset.bin"), true);
	REQUIRE(broken.has_value());
	CHECK(broken->Unlocked.IsEmpty());
	REQUIRE(broken->Broken.Size() == 1);
	const OpenedRecord& record = broken->Broken[0];
	CHECK(record.StreamPath == "Asset.bin");
	CHECK(record.Action == EFileAction::Edit);
	CHECK(record.WorkspaceName == "ws2");
	CHECK(record.UserName == "bob");
	CHECK(record.LockWorkspaceName == "ws2");
	CHECK(record.LockUserName == "bob");
	CHECK(record.LockTime != 0);

	Result<UnlockAnswer, RemoteError> again = Unlock(admin, OnePath("Asset.bin"), true);
	REQUIRE(again.has_value());
	CHECK(again->Broken.IsEmpty());

	const SubmitPlan plan = MakePlan({&victim->Files[0]}, {&asset_two});
	Result<BeginSubmitResult, RemoteError> lost = bob.BeginSubmit(plan);
	CHECK(CodeOf(lost) == EErrorCode::NotOpened);
	CHECK(PathsOf(lost) == OnePath("Asset.bin"));
}

TEST_CASE("Moves: a plain move, a move of an edited file, reverting one half reverts both, and FileLog shows the move")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Admin;

	const SessionTestContent a = MakeSessionContent(SessionTextBytes("a"));
	const SessionTestContent b = MakeSessionContent(SessionTextBytes("b"));
	const SessionTestContent b_edited = MakeSessionContent(SessionTextBytes("b edited"));
	const SessionTestContent c = MakeSessionContent(SessionTextBytes("c"));
	const SessionTestContent* contents[] = {&a, &b, &c};
	REQUIRE(SubmitAdds(client, Paths({"a.txt", "b.txt", "c.txt"}), contents).has_value());

	Result<MoveFilesResponse, RemoteError> moved = Move(client, "a.txt", "Moved/a.txt", ChangeId{1});
	REQUIRE(moved.has_value());
	REQUIRE(moved->Files.Size() == 1);
	const MovedFileRecord& plain = moved->Files[0];
	CHECK(plain.Target.StreamPath == "Moved/a.txt");
	CHECK(plain.Target.Action == EFileAction::MoveAdd);
	CHECK(plain.Target.MoveSource == "a.txt");
	REQUIRE(plain.bSourceOpened);
	CHECK(plain.Source.StreamPath == "a.txt");
	CHECK(plain.Source.Action == EFileAction::MoveDelete);
	CHECK(plain.Source.MoveTarget == "Moved/a.txt");
	CHECK(plain.Source.BaseChange == ChangeId{1});

	Result<MoveFilesResponse, RemoteError> resent = Move(client, "a.txt", "Moved/a.txt", ChangeId{1});
	REQUIRE(resent.has_value());
	CHECK(resent->Files[0].Target.MoveSource == "a.txt");
	CHECK(CodeOf(Move(client, "Moved/a.txt", "a.txt", ChangeId{1})) == EErrorCode::InvalidArgument);
	CHECK(CodeOf(Move(client, "c.txt", "b.txt", ChangeId{1})) == EErrorCode::AlreadyExists);

	REQUIRE(client.OpenFiles(EFileAction::Edit, OnePath("b.txt"), ChangeId{1}).has_value());
	Result<MoveFilesResponse, RemoteError> edited = Move(client, "b.txt", "Moved/b.txt", ChangeId{1});
	REQUIRE(edited.has_value());
	CHECK(edited->Files[0].Target.Action == EFileAction::MoveAdd);
	REQUIRE(edited->Files[0].bSourceOpened);
	CHECK(edited->Files[0].Source.BaseChange == ChangeId{1});

	REQUIRE(Move(client, "c.txt", "Moved/c.txt", ChangeId{1}).has_value());
	Result<Array<OpenedRecord>, RemoteError> reverted = Revert(client, OnePath("Moved/c.txt"));
	REQUIRE(reverted.has_value());
	REQUIRE(reverted->Size() == 2);
	bool reverted_add = false;
	bool reverted_delete = false;

	for (const OpenedRecord& record : *reverted)
	{
		reverted_add = reverted_add || (record.Action == EFileAction::MoveAdd && record.StreamPath == "Moved/c.txt");
		reverted_delete = reverted_delete || (record.Action == EFileAction::MoveDelete && record.StreamPath == "c.txt");
	}

	CHECK(reverted_add);
	CHECK(reverted_delete);

	Result<Array<OpenedRecord>, RemoteError> opened = ListOpened(client);
	REQUIRE(opened.has_value());
	CHECK(opened->Size() == 4);

	const SubmitPlan half = MakePlan({&plain.Target}, {&a});
	CHECK(CodeOf(client.BeginSubmit(half)) == EErrorCode::InvalidArgument);

	const SubmitPlan plan = MakePlan(
		{&plain.Target, &plain.Source, &edited->Files[0].Target, &edited->Files[0].Source},
		{&a, nullptr, &b_edited, nullptr});
	Result<CommitSubmitResponse, RemoteError> committed = client.BeginAndCommit(plan, Uploads({&a, &b_edited}));
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{2});

	Result<Array<FileRecord>, RemoteError> head = ListHead(client);
	REQUIRE(head.has_value());
	REQUIRE(head->Size() == 3);
	CHECK((*head)[0].StreamPath == "c.txt");
	CHECK((*head)[1].StreamPath == "Moved/a.txt");
	CHECK((*head)[1].ContentId == a.Content.Id);
	CHECK((*head)[2].StreamPath == "Moved/b.txt");
	CHECK((*head)[2].ContentId == b_edited.Content.Id);

	Result<Array<RevisionRecord>, RemoteError> target_log = FileHistory(client, "Moved/a.txt");
	REQUIRE(target_log.has_value());
	REQUIRE(target_log->Size() == 1);
	CHECK((*target_log)[0].Action == EFileAction::MoveAdd);
	CHECK((*target_log)[0].Change == ChangeId{2});
	Result<Array<RevisionRecord>, RemoteError> source_log = FileHistory(client, "a.txt");
	REQUIRE(source_log.has_value());
	REQUIRE(source_log->Size() == 2);
	CHECK((*source_log)[0].Action == EFileAction::MoveDelete);

	Result<Array<OpenedRecord>, RemoteError> after = ListOpened(client);
	REQUIRE(after.has_value());
	CHECK(after->IsEmpty());
}

TEST_CASE("A case-only rename is one MoveAdd row, submitted and listed with the new text")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Admin;

	const SessionTestContent readme = MakeSessionContent(SessionTextBytes("read me"));
	const SessionTestContent* contents[] = {&readme};
	REQUIRE(SubmitAdds(client, OnePath("Docs/readme.txt"), contents).has_value());

	Result<MoveFilesResponse, RemoteError> renamed = Move(client, "Docs/readme.txt", "Docs/README.txt", ChangeId{1});
	REQUIRE(renamed.has_value());
	const MovedFileRecord& record = renamed->Files[0];
	CHECK(!record.bSourceOpened);
	CHECK(record.Target.StreamPath == "Docs/README.txt");
	CHECK(record.Target.Action == EFileAction::MoveAdd);
	CHECK(record.Target.MoveSource == "Docs/readme.txt");
	CHECK(record.Target.BaseChange == ChangeId{1});

	Result<Array<OpenedRecord>, RemoteError> opened = ListOpened(client);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Size() == 1);
	CHECK((*opened)[0].StreamPath == "Docs/README.txt");

	const SubmitPlan plan = MakePlan({&record.Target}, {&readme});
	Result<CommitSubmitResponse, RemoteError> committed = client.BeginAndCommit(plan, Uploads({&readme}));
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{2});

	Result<Array<FileRecord>, RemoteError> head = ListHead(client);
	REQUIRE(head.has_value());
	REQUIRE(head->Size() == 1);
	CHECK((*head)[0].StreamPath == "Docs/README.txt");
	CHECK((*head)[0].ContentId == readme.Content.Id);
	CHECK((*head)[0].Change == ChangeId{2});

	Result<Array<RevisionRecord>, RemoteError> history = FileHistory(client, "Docs/README.txt");
	REQUIRE(history.has_value());
	REQUIRE(history->Size() == 2);
	CHECK((*history)[0].Action == EFileAction::MoveAdd);
	CHECK((*history)[0].Revision == 2);
}

TEST_CASE("A file is deleted and then added again at the same path")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Admin;

	const SessionTestContent first = MakeSessionContent(SessionTextBytes("first life"));
	const SessionTestContent second = MakeSessionContent(SessionTextBytes("second life"));
	const SessionTestContent* first_contents[] = {&first};
	const Array<String> path = OnePath("Phoenix.txt");
	REQUIRE(SubmitAdds(client, path, first_contents).has_value());
	CHECK(CodeOf(client.OpenFiles(EFileAction::Add, path)) == EErrorCode::AlreadyExists);
	CHECK(CodeOf(client.OpenFiles(EFileAction::Edit, OnePath("Never.txt"), ChangeId{1})) == EErrorCode::NotFound);

	SessionTestContent lying = MakeSessionContent(SessionTextBytes("an edit cut into three chunks of four"), 16);
	REQUIRE(lying.Content.Chunks.Size() == 3);
	lying.Content.Id = HashContent(SessionTextBytes("something else").ToByteView());
	Result<OpenFilesResponse, RemoteError> edited = client.OpenFiles(EFileAction::Edit, path, ChangeId{1});
	REQUIRE(edited.has_value());
	CHECK(CodeOf(client.BeginAndCommit(MakePlan({&edited->Files[0]}, {&lying}), Uploads({&lying}))) == EErrorCode::ContentMismatch);
	REQUIRE(Revert(client, path).has_value());

	Result<OpenFilesResponse, RemoteError> deleted = client.OpenFiles(EFileAction::Delete, path, ChangeId{1});
	REQUIRE(deleted.has_value());
	CHECK(deleted->Files[0].Action == EFileAction::Delete);
	CHECK(deleted->Files[0].BaseChange == ChangeId{1});
	CHECK(CodeOf(client.OpenFiles(EFileAction::Edit, path, ChangeId{1})) == EErrorCode::InvalidArgument);

	Result<CommitSubmitResponse, RemoteError> gone = client.BeginAndCommit(MakePlan({&deleted->Files[0]}, {nullptr}), Uploads({}));
	REQUIRE(gone.has_value());
	CHECK(gone->Change == ChangeId{2});
	Result<Array<FileRecord>, RemoteError> empty = ListHead(client);
	REQUIRE(empty.has_value());
	CHECK(empty->IsEmpty());

	Result<OpenFilesResponse, RemoteError> added = client.OpenFiles(EFileAction::Add, path);
	REQUIRE(added.has_value());
	CHECK(added->Files[0].Action == EFileAction::Add);
	CHECK(added->Files[0].HeadChange == ChangeId{});

	Result<CommitSubmitResponse, RemoteError> back = client.BeginAndCommit(MakePlan({&added->Files[0]}, {&second}), Uploads({&second}));
	REQUIRE(back.has_value());
	CHECK(back->Change == ChangeId{3});

	Result<Array<RevisionRecord>, RemoteError> history = FileHistory(client, path[0].View());
	REQUIRE(history.has_value());
	REQUIRE(history->Size() == 3);
	CHECK((*history)[0].Action == EFileAction::Add);
	CHECK((*history)[0].Revision == 3);
	CHECK((*history)[0].ContentId == second.Content.Id);
	CHECK((*history)[1].Action == EFileAction::Delete);

	ListChangedFilesRequest changed;
	changed.Stream = "//Game/Main";
	changed.FromChange = ChangeId{3};
	changed.ToChange = ChangeId{2};
	Result<Array<ListChangedFilesResponse>, RemoteError> back_to_deleted = client.CallStream<ListChangedFilesResponse>(changed);
	REQUIRE(back_to_deleted.has_value());
	REQUIRE((*back_to_deleted)[0].Files.Size() == 1);
	CHECK(IsRemovingAction((*back_to_deleted)[0].Files[0].Action));
	CHECK((*back_to_deleted)[0].Files[0].ContentId == ContentHash());
	changed.ToChange = ChangeId{1};
	Result<Array<ListChangedFilesResponse>, RemoteError> back_to_first = client.CallStream<ListChangedFilesResponse>(changed);
	REQUIRE(back_to_first.has_value());
	REQUIRE((*back_to_first)[0].Files.Size() == 1);
	CHECK((*back_to_first)[0].Files[0].ContentId == first.Content.Id);
	CHECK((*back_to_first)[0].Files[0].Change == ChangeId{1});
	changed.FromChange = ChangeId{1};
	changed.ToChange = ChangeId{9};
	CHECK(CodeOf(client.CallStream<ListChangedFilesResponse>(changed)) == EErrorCode::NotFound);
}

TEST_CASE("Numbered pending changes are created once per key, updated, listed, reopened into, submitted and deleted")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Admin;
	SessionTestClient& bob = fixture.Bob;

	CreatePendingChangeRequest create;
	create.CreateKey = UUID();
	create.Description = "first";
	Result<CreatePendingChangeResponse, RemoteError> created = client.Call<CreatePendingChangeResponse>(create);
	REQUIRE(created.has_value());
	CHECK(created->bCreated);
	CHECK(created->Change.Change != kDefaultPendingChange);
	CHECK(created->Change.WorkspaceName == "ws1");
	CHECK(created->Change.UserName == "admin");
	CHECK(created->Change.Description == "first");
	const PendingChangeId numbered = created->Change.Change;

	Result<CreatePendingChangeResponse, RemoteError> resent = client.Call<CreatePendingChangeResponse>(create);
	REQUIRE(resent.has_value());
	CHECK(!resent->bCreated);
	CHECK(resent->Change.Change == numbered);

	create.CreateKey = UUID();
	create.Description = "";
	Result<CreatePendingChangeResponse, RemoteError> spare = client.Call<CreatePendingChangeResponse>(create);
	REQUIRE(spare.has_value());
	CHECK(spare->Change.Change != numbered);

	UpdatePendingChangeRequest update;
	update.Change = numbered;
	update.Description = "First change";
	Result<UpdatePendingChangeResponse, RemoteError> updated = client.Call<UpdatePendingChangeResponse>(update);
	REQUIRE(updated.has_value());
	CHECK(updated->Change.Description == "First change");
	CHECK(CodeOf(bob.Call<UpdatePendingChangeResponse>(update)) == EErrorCode::PermissionDenied);

	REQUIRE(client.OpenFiles(EFileAction::Add, Paths({"One.txt", "Two.txt"}), {}, numbered).has_value());
	CHECK(CodeOf(bob.OpenFiles(EFileAction::Add, OnePath("Bob.txt"), {}, numbered)) == EErrorCode::PermissionDenied);
	CHECK(CodeOf(client.OpenFiles(EFileAction::Add, OnePath("Three.txt"), {}, PendingChangeId{999})) == EErrorCode::NotFound);

	Result<Array<ListPendingChangesResponse>, RemoteError> listed =
		client.CallStream<ListPendingChangesResponse>(ListPendingChangesRequest{});
	REQUIRE(listed.has_value());
	REQUIRE((*listed)[0].Changes.Size() == 2);
	CHECK((*listed)[0].Changes[0].Change == numbered);
	CHECK((*listed)[0].Changes[0].OpenedCount == 2);
	CHECK((*listed)[0].Changes[0].Description == "First change");
	Result<Array<ListPendingChangesResponse>, RemoteError> bob_listed =
		bob.CallStream<ListPendingChangesResponse>(ListPendingChangesRequest{});
	REQUIRE(bob_listed.has_value());
	CHECK((*bob_listed)[0].Changes.IsEmpty());
	ListPendingChangesRequest all;
	all.bAllWorkspaces = true;
	Result<Array<ListPendingChangesResponse>, RemoteError> all_listed = bob.CallStream<ListPendingChangesResponse>(all);
	REQUIRE(all_listed.has_value());
	CHECK((*all_listed)[0].Changes.Size() == 2);

	DeletePendingChangeRequest remove;
	remove.Change = numbered;
	CHECK(CodeOf(client.Call<DeletePendingChangeResponse>(remove)) == EErrorCode::InUse);
	remove.Change = spare->Change.Change;
	CHECK(CodeOf(bob.Call<DeletePendingChangeResponse>(remove)) == EErrorCode::PermissionDenied);
	Result<DeletePendingChangeResponse, RemoteError> deleted = client.Call<DeletePendingChangeResponse>(remove);
	REQUIRE(deleted.has_value());
	CHECK(deleted->bDeleted);
	Result<DeletePendingChangeResponse, RemoteError> deleted_again = client.Call<DeletePendingChangeResponse>(remove);
	REQUIRE(deleted_again.has_value());
	CHECK(!deleted_again->bDeleted);
	update.Change = spare->Change.Change;
	CHECK(CodeOf(client.Call<UpdatePendingChangeResponse>(update)) == EErrorCode::NotFound);

	ReopenFilesRequest reopen;
	reopen.Patterns = OnePath("Two.txt");
	reopen.bSetChange = true;
	reopen.Change = kDefaultPendingChange;
	Result<Array<OpenedRecord>, RemoteError> reopened = CallOpenedStream<ReopenFilesResponse>(client, reopen);
	REQUIRE(reopened.has_value());
	REQUIRE(reopened->Size() == 1);
	CHECK((*reopened)[0].Change == kDefaultPendingChange);
	CHECK(CallOpenedStream<ReopenFilesResponse>(client, reopen).has_value());

	ListOpenedRequest in_change;
	in_change.bOnlyChange = true;
	in_change.Change = numbered;
	Result<Array<OpenedRecord>, RemoteError> only = CallOpenedStream<ListOpenedResponse>(client, in_change);
	REQUIRE(only.has_value());
	REQUIRE(only->Size() == 1);
	CHECK((*only)[0].StreamPath == "One.txt");
	CHECK((*only)[0].Change == numbered);

	const SessionTestContent one = MakeSessionContent(SessionTextBytes("one"));
	const SubmitPlan plan = MakePlan({&(*only)[0]}, {&one}, numbered);
	Result<CommitSubmitResponse, RemoteError> committed = client.BeginAndCommit(plan, Uploads({&one}));
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{1});

	Result<Array<ListPendingChangesResponse>, RemoteError> after =
		client.CallStream<ListPendingChangesResponse>(ListPendingChangesRequest{});
	REQUIRE(after.has_value());
	CHECK((*after)[0].Changes.IsEmpty());
	Result<Array<OpenedRecord>, RemoteError> left = ListOpened(client);
	REQUIRE(left.has_value());
	REQUIRE(left->Size() == 1);
	CHECK((*left)[0].StreamPath == "Two.txt");

	DescribeChangeRequest describe;
	describe.Change = committed->Change;
	Result<Array<DescribeChangeResponse>, RemoteError> described = client.CallStream<DescribeChangeResponse>(describe);
	REQUIRE(described.has_value());
	CHECK((*described)[0].Change.Description == "Checkout test");
	CHECK((*described)[0].Files.Size() == 1);
}

TEST_CASE("ResolveRevisions answers head, @change, #n, and a removing record for what has no live revision")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Admin;

	const SessionTestContent one = MakeSessionContent(SessionTextBytes("one"));
	const SessionTestContent two = MakeSessionContent(SessionTextBytes("two"));
	const SessionTestContent other = MakeSessionContent(SessionTextBytes("other"));
	const SessionTestContent* contents[] = {&one, &other};
	REQUIRE(SubmitAdds(client, Paths({"r.txt", "s.txt"}), contents).has_value());
	Result<OpenFilesResponse, RemoteError> edit = client.OpenFiles(EFileAction::Edit, OnePath("r.txt"), ChangeId{1});
	REQUIRE(edit.has_value());
	REQUIRE(client.BeginAndCommit(MakePlan({&edit->Files[0]}, {&two}), Uploads({&two})).has_value());
	Result<OpenFilesResponse, RemoteError> remove = client.OpenFiles(EFileAction::Delete, OnePath("r.txt"), ChangeId{2});
	REQUIRE(remove.has_value());
	REQUIRE(client.BeginAndCommit(MakePlan({&remove->Files[0]}, {nullptr}), Uploads({})).has_value());

	ResolveRevisionsRequest resolve;
	resolve.Stream = "//Game/Main";
	const auto add_query = [&resolve](const char* path, ChangeId at, uint32 number) {
		RevisionQuery& query = resolve.Queries.EmplaceBack();
		query.StreamPath = path;
		query.AtChange = at;
		query.Number = number;
	};
	add_query("r.txt", ChangeId{1}, 0);
	add_query("r.txt", kHeadChange, 2);
	add_query("r.txt", kHeadChange, 0);
	add_query("r.txt", kHeadChange, 3);
	add_query("s.txt", kHeadChange, 0);
	add_query("missing.txt", kHeadChange, 0);
	add_query("r.txt", kHeadChange, 9);
	add_query("R.TXT", ChangeId{2}, 0);

	Result<ResolveRevisionsResponse, RemoteError> resolved = client.Call<ResolveRevisionsResponse>(resolve);
	REQUIRE(resolved.has_value());
	REQUIRE(resolved->Files.Size() == 8);
	const Array<FileRecord>& files = resolved->Files;
	CHECK(files[0].Change == ChangeId{1});
	CHECK(files[0].ContentId == one.Content.Id);
	CHECK(files[0].StreamPath == "r.txt");
	CHECK(files[1].Change == ChangeId{2});
	CHECK(files[1].ContentId == two.Content.Id);
	CHECK(files[2].Action == EFileAction::Delete);
	CHECK(files[2].Change == ChangeId{3});
	CHECK(files[2].File == files[0].File);
	CHECK(files[2].ContentId == ContentHash());
	CHECK(files[2].Size == 0);
	CHECK(files[3].Action == EFileAction::Delete);
	CHECK(files[3].Change == ChangeId{3});
	CHECK(files[4].ContentId == other.Content.Id);
	CHECK(files[4].Action == EFileAction::Add);
	CHECK(files[5].StreamPath == "missing.txt");
	CHECK(IsRemovingAction(files[5].Action));
	CHECK(files[5].File == FileId{});
	CHECK(files[5].Change == ChangeId{});
	CHECK(IsRemovingAction(files[6].Action));
	CHECK(files[6].File == FileId{});
	CHECK(files[7].ContentId == two.Content.Id);
	CHECK(files[7].StreamPath == "r.txt");

	add_query("r.txt", ChangeId{99}, 0);
	CHECK(CodeOf(client.Call<ResolveRevisionsResponse>(resolve)) == EErrorCode::NotFound);
	resolve.Stream = "//Nowhere/Main";
	CHECK(CodeOf(client.Call<ResolveRevisionsResponse>(resolve)) == EErrorCode::NotFound);
}

TEST_CASE("Logout revokes the token and ends the session's login and workspace")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& bob = fixture.Bob;

	LogoutRequest logout;
	logout.Token = fixture.BobToken;
	Result<LogoutResponse, RemoteError> logged_out = bob.Call<LogoutResponse>(logout);
	REQUIRE(logged_out.has_value());
	CHECK(logged_out->bRevoked);
	CHECK(CodeOf(ListOpened(bob)) == EErrorCode::Unauthenticated);
	CHECK(CodeOf(bob.UseWorkspace("ws2")) == EErrorCode::Unauthenticated);
	CHECK(CodeOf(bob.Login(fixture.BobToken.View())) == EErrorCode::Unauthenticated);

	Result<LogoutResponse, RemoteError> resent = bob.Call<LogoutResponse>(logout);
	REQUIRE(resent.has_value());
	CHECK(!resent->bRevoked);
	logout.Token = "not a token";
	Result<LogoutResponse, RemoteError> garbled = bob.Call<LogoutResponse>(logout);
	REQUIRE(garbled.has_value());
	CHECK(!garbled->bRevoked);
	logout.Token = "";
	CHECK(bob.Call<LogoutResponse>(logout).has_value());

	REQUIRE(bob.Login(fixture.Server.Info.AdminToken.View()).has_value());
	CHECK(CodeOf(ListOpened(bob)) == EErrorCode::NoWorkspace);
	CHECK(ListOpened(fixture.Admin).has_value());
}

TEST_CASE("Every checkout request before UseWorkspace is refused as NoWorkspace")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient client;
	REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());

	const Array<String> one = OnePath("a.txt");
	CHECK(CodeOf(client.OpenFiles(EFileAction::Add, one)) == EErrorCode::NoWorkspace);
	CHECK(CodeOf(Move(client, "a.txt", "b.txt", ChangeId{1})) == EErrorCode::NoWorkspace);
	CHECK(CodeOf(Revert(client, one)) == EErrorCode::NoWorkspace);
	ReopenFilesRequest reopen;
	reopen.Patterns = one;
	CHECK(CodeOf(client.CallStream<ReopenFilesResponse>(reopen)) == EErrorCode::NoWorkspace);
	LockFilesRequest lock;
	lock.Patterns = one;
	CHECK(CodeOf(client.CallStream<LockFilesResponse>(lock)) == EErrorCode::NoWorkspace);
	CHECK(CodeOf(Unlock(client, one, true)) == EErrorCode::NoWorkspace);
	CHECK(CodeOf(ListOpened(client)) == EErrorCode::NoWorkspace);
	CreatePendingChangeRequest create;
	create.CreateKey = UUID();
	CHECK(CodeOf(client.Call<CreatePendingChangeResponse>(create)) == EErrorCode::NoWorkspace);
	UpdatePendingChangeRequest update;
	update.Change = PendingChangeId{1};
	CHECK(CodeOf(client.Call<UpdatePendingChangeResponse>(update)) == EErrorCode::NoWorkspace);
	DeletePendingChangeRequest remove;
	remove.Change = PendingChangeId{1};
	CHECK(CodeOf(client.Call<DeletePendingChangeResponse>(remove)) == EErrorCode::NoWorkspace);
	CHECK(CodeOf(client.CallStream<ListPendingChangesResponse>(ListPendingChangesRequest{})) == EErrorCode::NoWorkspace);
	ScheduleResolveRequest schedule;
	schedule.Files.EmplaceBack().StreamPath = "a.txt";
	CHECK(CodeOf(client.Call<ScheduleResolveResponse>(schedule)) == EErrorCode::NoWorkspace);
	RecordResolveRequest resolve;
	resolve.Files.EmplaceBack().StreamPath = "a.txt";
	resolve.Files[0].NewBase = ChangeId{1};
	CHECK(CodeOf(client.Call<RecordResolveResponse>(resolve)) == EErrorCode::NoWorkspace);

	ResolveRevisionsRequest revisions;
	revisions.Stream = "//Game/Main";
	revisions.Queries.EmplaceBack().StreamPath = "a.txt";
	Result<ResolveRevisionsResponse, RemoteError> answered = client.Call<ResolveRevisionsResponse>(revisions);
	REQUIRE(answered.has_value());
	CHECK(IsRemovingAction(answered->Files[0].Action));
	CHECK(client.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{}).has_value());
}
