// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Content/ContentTestData.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>
#include <Shared/SameBytes.hpp>

#include <atomic>
#include <thread>

using namespace CR;

namespace {

template <typename T>
EErrorCode CodeOf(const Result<T, RemoteError>& result)
{
	return result.has_value() ? EErrorCode::None : result.error().Code();
}

struct SubmitFixture
{
	SessionTestServer Server;
	SessionTestClient Client;

	Result<> SetUp()
	{
		CR_TRY(Server.Start());
		CR_TRY(Client.ConnectAndLogin(Server.Port(), Server.Info.AdminToken.View()));
		CR_TRY(Client.CreateWorkspace("ws1"));
		CR_TRY(Client.UseWorkspace("ws1"));

		return {};
	}
};

ByteBuffer MakeBinary(size_t size)
{
	ByteBuffer bytes = MakeRandomBytes(size, 7);
	bytes.Fill(size / 2, size / 4, std::byte{0});

	return bytes;
}

} // namespace

TEST_CASE("A text file and a 20 MiB binary are submitted, listed, described, logged and fetched back")
{
	SubmitFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Client;

	const SessionTestContent text = MakeSessionContent(SessionTextBytes("int main() { return 0; }\n"));
	const SessionTestContent binary = MakeSessionContent(MakeBinary(20 * 1024 * 1024));
	REQUIRE(binary.Content.Chunks.Size() == 20);
	REQUIRE(binary.Content.Chunks[6].Hash == binary.Content.Chunks[7].Hash);

	Array<String> paths;
	paths.PushBack("Source/Main.cpp");
	paths.PushBack("Content/Level.bin");
	const SessionTestContent* contents[] = {&text, &binary};

	Result<OpenFilesResponse, RemoteError> opened = client.OpenForAdd(paths);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Files.Size() == 2);
	CHECK(opened->Files[0].StreamPath == "Source/Main.cpp");
	CHECK(opened->Files[1].WorkspaceName == "ws1");
	CHECK(client.OpenForAdd(paths).has_value());

	const SubmitPlan plan = MakeSessionAddPlan(paths, contents, "First submit");
	Result<BeginSubmitResult, RemoteError> begun = client.BeginSubmit(plan);
	REQUIRE(begun.has_value());
	CHECK(begun->Submitted == ChangeId{});
	CHECK(begun->Missing.Size() == 12);

	Result<uint32, RemoteError> stored_text = client.PutMissing(text, begun->Missing);
	REQUIRE(stored_text.has_value());
	CHECK(*stored_text == 1);
	Result<uint32, RemoteError> stored_binary = client.PutMissing(binary, begun->Missing);
	REQUIRE(stored_binary.has_value());
	CHECK(*stored_binary == 11);
	Result<uint32, RemoteError> resent = client.PutMissing(binary, begun->Missing);
	REQUIRE(resent.has_value());
	CHECK(*resent == 0);

	Result<BeginSubmitResult, RemoteError> begun_again = client.BeginSubmit(plan);
	REQUIRE(begun_again.has_value());
	CHECK(begun_again->Missing.IsEmpty());

	Result<CommitSubmitResponse, RemoteError> committed = client.CommitSubmit(plan.SubmitKey);
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{1});
	CHECK(!committed->bAlreadyCommitted);

	Result<CommitSubmitResponse, RemoteError> recommitted = client.CommitSubmit(plan.SubmitKey);
	REQUIRE(recommitted.has_value());
	CHECK(recommitted->Change == committed->Change);
	CHECK(recommitted->bAlreadyCommitted);

	Result<BeginSubmitResult, RemoteError> begun_after = client.BeginSubmit(plan);
	REQUIRE(begun_after.has_value());
	CHECK(begun_after->Submitted == committed->Change);

	ListFilesRequest list;
	list.Stream = "//Game/Main";
	Result<Array<ListFilesResponse>, RemoteError> files = client.CallStream<ListFilesResponse>(list);
	REQUIRE(files.has_value());
	REQUIRE(files->Size() == 1);
	const ListFilesResponse& listing = (*files)[0];
	CHECK(listing.Change == committed->Change);
	REQUIRE(listing.Files.Size() == 2);
	CHECK(listing.Files[0].StreamPath == "Content/Level.bin");
	CHECK(listing.Files[0].ContentId == binary.Content.Id);
	CHECK(listing.Files[0].Size == binary.Content.Size);
	CHECK(listing.Files[1].StreamPath == "Source/Main.cpp");

	DescribeChangeRequest describe;
	describe.Change = committed->Change;
	Result<Array<DescribeChangeResponse>, RemoteError> described = client.CallStream<DescribeChangeResponse>(describe);
	REQUIRE(described.has_value());
	REQUIRE(described->Size() == 1);
	CHECK((*described)[0].Change.Description == "First submit");
	CHECK((*described)[0].Change.WorkspaceName == "ws1");
	CHECK((*described)[0].Change.Stream == "//Game/Main");
	CHECK((*described)[0].Files.Size() == 2);

	describe.Change = ChangeId{99};
	CHECK(CodeOf(client.CallStream<DescribeChangeResponse>(describe)) == EErrorCode::NotFound);

	ListChangesRequest changes;
	changes.Stream = "//Game/Main";
	changes.DescriptionLimit = 5;
	Result<Array<ListChangesResponse>, RemoteError> logged = client.CallStream<ListChangesResponse>(changes);
	REQUIRE(logged.has_value());
	REQUIRE(logged->Size() == 1);
	REQUIRE((*logged)[0].Changes.Size() == 1);
	CHECK((*logged)[0].Changes[0].Description == "First");

	FileLogRequest file_log;
	file_log.Stream = "//Game/Main";
	file_log.StreamPath = "Source/Main.cpp";
	Result<Array<FileLogResponse>, RemoteError> history = client.CallStream<FileLogResponse>(file_log);
	REQUIRE(history.has_value());
	REQUIRE((*history)[0].Revisions.Size() == 1);
	CHECK((*history)[0].Revisions[0].Revision == 1);
	CHECK((*history)[0].Revisions[0].ContentId == text.Content.Id);
	file_log.StreamPath = "Never/There.txt";
	CHECK(CodeOf(client.CallStream<FileLogResponse>(file_log)) == EErrorCode::NotFound);

	ListChangedFilesRequest changed;
	changed.Stream = "//Game/Main";
	Result<Array<ListChangedFilesResponse>, RemoteError> differences = client.CallStream<ListChangedFilesResponse>(changed);
	REQUIRE(differences.has_value());
	CHECK((*differences)[0].ToChange == committed->Change);
	CHECK((*differences)[0].Files.Size() == 2);

	Result<ByteBuffer, RemoteError> fetched_binary = client.FetchContent(binary.Content.Id);
	REQUIRE(fetched_binary.has_value());
	CHECK(SameBytes(fetched_binary->ToByteView(), binary.Bytes.ToByteView()));
	Result<ByteBuffer, RemoteError> fetched_text = client.FetchContent(text.Content.Id);
	REQUIRE(fetched_text.has_value());
	CHECK(SameBytes(fetched_text->ToByteView(), text.Bytes.ToByteView()));

	GetChunkListsRequest unknown;
	unknown.Contents.PushBack(HashContent(SessionTextBytes("never stored").ToByteView()));
	CHECK(CodeOf(client.CallStream<GetChunkListsResponse>(unknown)) == EErrorCode::NotFound);

	GetChunksRequest missing_chunk;
	missing_chunk.Hashes.PushBack(unknown.Contents[0]);
	CHECK(CodeOf(client.CallStream<GetChunksResponse>(missing_chunk)) == EErrorCode::NotFound);

	ListOpenedRequest list_opened;
	Result<Array<ListOpenedResponse>, RemoteError> still_opened = client.CallStream<ListOpenedResponse>(list_opened);
	REQUIRE(still_opened.has_value());
	CHECK((*still_opened)[0].Files.IsEmpty());
}

TEST_CASE("Pipelined requests are answered in order")
{
	SubmitFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Client;

	HasChunksRequest has;
	has.Hashes.PushBack(HashContent(SessionTextBytes("a").ToByteView()));
	GetServerInfoRequest info;
	Result<uint64> first = client.Send(has);
	Result<uint64> second = client.Send(info);
	Result<uint64> third = client.Send(has);
	REQUIRE(first.has_value());
	REQUIRE(second.has_value());
	REQUIRE(third.has_value());

	Result<HasChunksResponse, RemoteError> first_answer = ReceiveMessage<HasChunksResponse>(client.Stream(), *first);
	REQUIRE(first_answer.has_value());
	CHECK(first_answer->Missing.Size() == 1);
	Result<GetServerInfoResponse, RemoteError> second_answer = ReceiveMessage<GetServerInfoResponse>(client.Stream(), *second);
	REQUIRE(second_answer.has_value());
	CHECK(second_answer->WorkspaceName == "ws1");
	CHECK(second_answer->UserName == "admin");
	REQUIRE(second_answer->Streams.Size() == 1);
	CHECK(second_answer->Streams[0] == "//Game/Main");
	CHECK(ReceiveMessage<HasChunksResponse>(client.Stream(), *third).has_value());
}

TEST_CASE("A corrupted chunk is refused as ContentMismatch and nothing of its request is stored")
{
	SubmitFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Client;

	const SessionTestContent good = MakeSessionContent(MakeRandomBytes(3000, 1));
	const SessionTestContent bad = MakeSessionContent(MakeRandomBytes(3000, 2));

	PutChunksRequest put;

	for (const SessionTestContent* content : {&good, &bad})
	{
		WireChunk& chunk = put.Chunks.EmplaceBack();
		chunk.Hash = content->Content.Chunks[0].Hash;
		chunk.Codec = content->Encoded[0].Codec;
		chunk.Size = content->Content.Chunks[0].Size;
		chunk.Bytes = ByteBuffer(content->Encoded[0].Bytes.ToByteView());
	}

	put.Chunks[1].Bytes[10] = static_cast<std::byte>(static_cast<uint8>(put.Chunks[1].Bytes[10]) ^ 0xFF);

	Result<PutChunksResponse, RemoteError> refused = client.Call<PutChunksResponse>(put);
	REQUIRE(!refused.has_value());
	CHECK(refused.error().Code() == EErrorCode::ContentMismatch);

	HasChunksRequest has;
	has.Hashes.PushBack(good.Content.Chunks[0].Hash);
	has.Hashes.PushBack(bad.Content.Chunks[0].Hash);
	Result<HasChunksResponse, RemoteError> missing = client.Call<HasChunksResponse>(has);
	REQUIRE(missing.has_value());
	CHECK(missing->Missing.Size() == 2);
	CHECK(fixture.Server.Instance.GetPort() != 0);
}

TEST_CASE("A chunk list that doesn't make up its content id is refused at commit as ContentMismatch")
{
	SubmitFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Client;

	SessionTestContent lying = MakeSessionContent(MakeRandomBytes(3 * 1024 * 1024, 3));
	REQUIRE(lying.Content.Chunks.Size() == 3);
	lying.Content.Id = HashContent(SessionTextBytes("something else entirely").ToByteView());

	Array<String> paths;
	paths.PushBack("Content/Lie.bin");
	const SessionTestContent* contents[] = {&lying};
	REQUIRE(client.OpenForAdd(paths).has_value());
	const SubmitPlan plan = MakeSessionAddPlan(paths, contents, "A lie");
	Result<BeginSubmitResult, RemoteError> begun = client.BeginSubmit(plan);
	REQUIRE(begun.has_value());
	REQUIRE(client.PutMissing(lying, begun->Missing).has_value());

	Result<CommitSubmitResponse, RemoteError> committed = client.CommitSubmit(plan.SubmitKey);
	REQUIRE(!committed.has_value());
	CHECK(committed.error().Code() == EErrorCode::ContentMismatch);

	ListFilesRequest list;
	list.Stream = "//Game/Main";
	Result<Array<ListFilesResponse>, RemoteError> files = client.CallStream<ListFilesResponse>(list);
	REQUIRE(files.has_value());
	CHECK((*files)[0].Files.IsEmpty());
}

TEST_CASE("A commit before the chunks arrive fails as MissingChunks, and succeeds once they do")
{
	SubmitFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& client = fixture.Client;

	const SessionTestContent small = MakeSessionContent(SessionTextBytes("small"));
	const SessionTestContent large = MakeSessionContent(MakeRandomBytes(2 * 1024 * 1024 + 5, 4));
	Array<String> paths;
	paths.PushBack("small.txt");
	paths.PushBack("large.bin");
	const SessionTestContent* contents[] = {&small, &large};
	REQUIRE(client.OpenForAdd(paths).has_value());
	const SubmitPlan plan = MakeSessionAddPlan(paths, contents, "Missing chunks");
	Result<BeginSubmitResult, RemoteError> begun = client.BeginSubmit(plan);
	REQUIRE(begun.has_value());

	CHECK(CodeOf(client.CommitSubmit(plan.SubmitKey)) == EErrorCode::MissingChunks);
	REQUIRE(client.PutMissing(large, begun->Missing).has_value());
	CHECK(CodeOf(client.CommitSubmit(plan.SubmitKey)) == EErrorCode::MissingChunks);
	REQUIRE(client.PutMissing(small, begun->Missing).has_value());

	Result<CommitSubmitResponse, RemoteError> committed = client.CommitSubmit(plan.SubmitKey);
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{1});
	CHECK(CodeOf(client.CommitSubmit(UUID())) == EErrorCode::NotFound);
}

TEST_CASE("Two workspaces racing to add the same path: one submits and the other finds it already exists")
{
	SubmitFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	SessionTestClient& first = fixture.Client;
	SessionTestClient second;
	REQUIRE(second.ConnectAndLogin(fixture.Server.Port(), fixture.Server.Info.AdminToken.View()).has_value());
	REQUIRE(second.CreateWorkspace("ws2").has_value());
	REQUIRE(second.UseWorkspace("ws2").has_value());

	const SessionTestContent mine = MakeSessionContent(SessionTextBytes("mine"));
	const SessionTestContent theirs = MakeSessionContent(SessionTextBytes("theirs"));
	Array<String> paths;
	paths.PushBack("Shared.txt");
	const SessionTestContent* first_contents[] = {&mine};
	const SessionTestContent* second_contents[] = {&theirs};

	REQUIRE(first.OpenForAdd(paths).has_value());
	REQUIRE(second.OpenForAdd(paths).has_value());
	const SubmitPlan first_plan = MakeSessionAddPlan(paths, first_contents, "Mine");
	const SubmitPlan second_plan = MakeSessionAddPlan(paths, second_contents, "Theirs");
	Result<BeginSubmitResult, RemoteError> first_begun = first.BeginSubmit(first_plan);
	Result<BeginSubmitResult, RemoteError> second_begun = second.BeginSubmit(second_plan);
	REQUIRE(first_begun.has_value());
	REQUIRE(second_begun.has_value());
	REQUIRE(first.PutMissing(mine, first_begun->Missing).has_value());
	REQUIRE(second.PutMissing(theirs, second_begun->Missing).has_value());

	REQUIRE(first.CommitSubmit(first_plan.SubmitKey).has_value());
	Result<CommitSubmitResponse, RemoteError> lost = second.CommitSubmit(second_plan.SubmitKey);
	REQUIRE(!lost.has_value());
	CHECK(lost.error().Code() == EErrorCode::AlreadyExists);
	CHECK(lost.error().Message().Contains("Shared.txt"));
	REQUIRE(lost.error().Paths().Size() == 1);
	CHECK(lost.error().Paths()[0] == "Shared.txt");
}

TEST_CASE("Eight clients submitting at once get distinct, dense change numbers")
{
	constexpr uint32 kClients = 8;
	SessionTestServer server;
	REQUIRE(server.Start().has_value());

	std::atomic<uint64> change_bits = 0;
	std::atomic<uint32> failures = 0;
	Array<std::thread> threads;

	for (uint32 index = 0; index < kClients; ++index)
	{
		threads.EmplaceBack([&server, &change_bits, &failures, index]() {
			SessionTestClient client;
			const String workspace = Format("racer{}", index);
			const SessionTestContent content = MakeSessionContent(MakeRandomBytes(1500 * 1024, 100 + index), 512 * 1024);
			Array<String> paths;
			paths.PushBack(Format("Racer{}/File.bin", index));
			const SessionTestContent* contents[] = {&content};

			Result<LoginResponse, RemoteError> login = client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View());
			Result<CommitSubmitResponse, RemoteError> committed = RemoteError(CR_MAKE_ERROR("not run"));

			if (login.has_value() && client.CreateWorkspace(workspace.View()).has_value() && client.UseWorkspace(workspace.View()).has_value())
			{
				committed = client.SubmitFiles(paths, contents, "Racing");
			}

			if (!committed.has_value() || static_cast<uint64>(committed->Change) == 0 || static_cast<uint64>(committed->Change) > 64)
			{
				failures.fetch_add(1);

				return;
			}

			change_bits.fetch_or(uint64(1) << (static_cast<uint64>(committed->Change) - 1));
		});
	}

	for (std::thread& thread : threads)
	{
		thread.join();
	}

	CHECK(failures.load() == 0);
	CHECK(change_bits.load() == (uint64(1) << kClients) - 1);
}
