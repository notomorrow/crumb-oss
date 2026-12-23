// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Protocol/ErrorMessage.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/SessionMessages.hpp>

using namespace CR;

namespace {

HelloResponse MakeHelloResponse()
{
	HelloResponse response;
	response.ServerId = UUID(0x0123456789ABCDEFull, 0xFEDCBA9876543210ull);
	response.ChunkMinSize = 256 * 1024;
	response.ChunkAverageSize = 1024 * 1024;
	response.ChunkMaxSize = 4 * 1024 * 1024;
	response.ChunkNormalizationLevel = 2;
	response.ChunkGearSeed = 0x6372756D62636463ull;

	return response;
}


void SendRawPayload(FrameStream& stream, EMessageType type, uint64 request_id, ConstByteView payload)
{
	REQUIRE(WriteFrame(stream, type, EFrameFlags::None, request_id, payload).has_value());
}

} // namespace

TEST_CASE("Session messages round trip through frames on the in-memory pipe")
{
	MemoryFramePipe pipe;

	HelloRequest hello;
	REQUIRE(SendMessage(pipe.Client(), 1, hello).has_value());
	Result<Frame> hello_frame = ReadFrame(pipe.Server());
	REQUIRE(hello_frame.has_value());
	CHECK(hello_frame->Header.Type == EMessageType::Hello);
	Result<HelloRequest> hello_back = DecodeMessage<HelloRequest>(hello_frame->Payload.ToByteView());
	REQUIRE(hello_back.has_value());
	CHECK(hello_back->ProtocolVersion == kProtocolVersion);
	CHECK(hello_back->OldestProtocolVersion == kOldestProtocolVersion);
	CHECK(hello_back->CrumbVersion == kCrumbVersion);

	const HelloResponse response = MakeHelloResponse();
	REQUIRE(SendMessage(pipe.Server(), 1, response).has_value());
	Result<HelloResponse, RemoteError> response_back = ReceiveMessage<HelloResponse>(pipe.Client(), 1);
	REQUIRE(response_back.has_value());
	CHECK(response_back->ServerId == response.ServerId);
	CHECK(response_back->ChunkMinSize == response.ChunkMinSize);
	CHECK(response_back->ChunkAverageSize == response.ChunkAverageSize);
	CHECK(response_back->ChunkMaxSize == response.ChunkMaxSize);
	CHECK(response_back->ChunkNormalizationLevel == 2);
	CHECK(response_back->ChunkGearSeed == response.ChunkGearSeed);

	LoginRequest login;
	login.Method = ELoginMethod::Password;
	login.UserName = "ethan";
	login.Password = "correct horse \xC3\xA9";
	REQUIRE(SendMessage(pipe.Client(), 2, login).has_value());
	Result<Frame> login_frame = ReadFrame(pipe.Server());
	REQUIRE(login_frame.has_value());
	Result<LoginRequest> login_back = DecodeMessage<LoginRequest>(login_frame->Payload.ToByteView());
	REQUIRE(login_back.has_value());
	CHECK(login_back->Method == ELoginMethod::Password);
	CHECK(login_back->UserName == "ethan");
	CHECK(login_back->Password == "correct horse \xC3\xA9");
	CHECK(login_back->Token.IsEmpty());

	LoginResponse logged_in;
	logged_in.User = UserId(42);
	logged_in.UserName = "ethan";
	logged_in.Token = "0123456789abcdef";
	logged_in.TokenExpiry = 1'900'000'000;
	REQUIRE(SendMessage(pipe.Server(), 2, logged_in).has_value());
	Result<LoginResponse, RemoteError> logged_in_back = ReceiveMessage<LoginResponse>(pipe.Client(), 2);
	REQUIRE(logged_in_back.has_value());
	CHECK(logged_in_back->User == UserId(42));
	CHECK(logged_in_back->Token == "0123456789abcdef");
	CHECK(logged_in_back->TokenExpiry == 1'900'000'000);

	UseWorkspaceRequest use;
	use.WorkspaceName = "ethan-mac-main";
	REQUIRE(SendMessage(pipe.Client(), 3, use).has_value());
	Result<Frame> use_frame = ReadFrame(pipe.Server());
	REQUIRE(use_frame.has_value());
	Result<UseWorkspaceRequest> use_back = DecodeMessage<UseWorkspaceRequest>(use_frame->Payload.ToByteView());
	REQUIRE(use_back.has_value());
	CHECK(use_back->WorkspaceName == "ethan-mac-main");

	UseWorkspaceResponse bound;
	bound.Workspace = WorkspaceId(5);
	bound.Stream = StreamId(6);
	bound.StreamRoot = "//Game/Main";
	REQUIRE(SendMessage(pipe.Server(), 3, bound).has_value());
	Result<UseWorkspaceResponse, RemoteError> bound_back = ReceiveMessage<UseWorkspaceResponse>(pipe.Client(), 3);
	REQUIRE(bound_back.has_value());
	CHECK(bound_back->Workspace == WorkspaceId(5));
	CHECK(bound_back->Stream == StreamId(6));
	CHECK(bound_back->StreamRoot == "//Game/Main");

	CHECK(pipe.PendingToClient() == 0);
	CHECK(pipe.PendingToServer() == 0);
}

TEST_CASE("An Error frame becomes a RemoteError carrying the server's code and text")
{
	MemoryFramePipe pipe;
	REQUIRE(SendError(pipe.Server(), 9, EMessageType::LockFiles, EErrorCode::LockedByOther, "Held by sam").has_value());

	Result<Frame> raw = ReadFrame(pipe.Client());
	REQUIRE(raw.has_value());
	CHECK(raw->Header.Type == EMessageType::LockFiles);
	CHECK(raw->Header.Flags == EFrameFlags::Error);
	CHECK(raw->Header.RequestId == 9);

	REQUIRE(SendError(pipe.Server(), 9, EMessageType::LockFiles, EErrorCode::LockedByOther, "Held by sam").has_value());
	Result<LoginResponse, RemoteError> failed = ReceiveMessage<LoginResponse>(pipe.Client(), 9);
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Code() == EErrorCode::LockedByOther);
	CHECK(failed.error().IsFromServer());
	CHECK(failed.error().Message() == "Held by sam");

	REQUIRE(SendError(pipe.Server(), 10, EMessageType::Error, EErrorCode::OutOfDate, "Sync first").has_value());
	Result<HelloResponse, RemoteError> out_of_date = ReceiveMessage<HelloResponse>(pipe.Client(), 10);
	REQUIRE_FALSE(out_of_date.has_value());
	CHECK(out_of_date.error().Code() == EErrorCode::OutOfDate);

	ErrorMessage unknown_code;
	unknown_code.Code = static_cast<EErrorCode>(999);
	unknown_code.Message = "From the future";
	REQUIRE(SendMessage(pipe.Server(), 11, unknown_code, EFrameFlags::Error).has_value());
	Result<HelloResponse, RemoteError> future = ReceiveMessage<HelloResponse>(pipe.Client(), 11);
	REQUIRE_FALSE(future.has_value());
	CHECK(std::to_underlying(future.error().Code()) == 999);

	ErrorMessage no_code;
	no_code.Code = EErrorCode::None;
	REQUIRE(SendMessage(pipe.Server(), 12, no_code, EFrameFlags::Error).has_value());
	Result<HelloResponse, RemoteError> coded = ReceiveMessage<HelloResponse>(pipe.Client(), 12);
	REQUIRE_FALSE(coded.has_value());
	CHECK(coded.error().Code() == EErrorCode::Internal);

	const Error plain = coded.error();
	CHECK(plain.Message().IsEmpty());
}

TEST_CASE("RemoteError keeps its code, and a local failure has code None")
{
	const RemoteError remote(EErrorCode::NeedsResolve, "Resolve first");
	CHECK(remote.Code() == EErrorCode::NeedsResolve);
	CHECK(remote.Message() == "Resolve first");

	const RemoteError local(Error("Connection lost"));
	CHECK(local.Code() == EErrorCode::None);
	CHECK_FALSE(local.IsFromServer());

	MemoryFramePipe pipe;
	Result<HelloResponse, RemoteError> nothing = ReceiveMessage<HelloResponse>(pipe.Client(), 1);
	REQUIRE_FALSE(nothing.has_value());
	CHECK(nothing.error().Code() == EErrorCode::None);

	const auto propagate = [&pipe]() -> Result<uint32> {
		CR_TRY_ASSIGN(const HelloResponse response, ReceiveMessage<HelloResponse>(pipe.Client(), 1));
		return response.ProtocolVersion;
	};
	CHECK_FALSE(propagate().has_value());
}

TEST_CASE("A response for another request, of another type, or with unexpected frames is refused")
{
	MemoryFramePipe pipe;
	REQUIRE(SendMessage(pipe.Server(), 2, MakeHelloResponse()).has_value());
	Result<HelloResponse, RemoteError> wrong_id = ReceiveMessage<HelloResponse>(pipe.Client(), 1);
	REQUIRE_FALSE(wrong_id.has_value());
	CHECK(wrong_id.error().Message().Contains("request 2"));

	REQUIRE(SendMessage(pipe.Server(), 1, MakeHelloResponse()).has_value());
	Result<LoginResponse, RemoteError> wrong_type = ReceiveMessage<LoginResponse>(pipe.Client(), 1);
	REQUIRE_FALSE(wrong_type.has_value());
	CHECK(wrong_type.error().Message().Contains("Hello"));

	REQUIRE(SendMessage(pipe.Server(), 1, MakeHelloResponse(), EFrameFlags::More).has_value());
	CHECK_FALSE(ReceiveMessage<HelloResponse>(pipe.Client(), 1).has_value());

	REQUIRE(SendMessage(pipe.Server(), 1, MakeHelloResponse(), EFrameFlags::More).has_value());
	bool more = false;
	Result<HelloResponse, RemoteError> streamed = ReceiveMessage<HelloResponse>(pipe.Client(), 1, more);
	REQUIRE(streamed.has_value());
	CHECK(more);
}

TEST_CASE("A truncated, oversized or invalid field in a message fails cleanly without a large allocation")
{
	SUBCASE("A string length far past the payload")
	{
		ByteWriter writer;
		writer.Write(uint32(0xFFFFFFF0u));
		writer.Write(uint32(0));
		Result<UseWorkspaceRequest> request = DecodeMessage<UseWorkspaceRequest>(writer.View());
		REQUIRE_FALSE(request.has_value());
		CHECK(request.error().Message().Contains("workspace name"));
		CHECK(request.error().Message().Contains("4294967280"));
	}

	SUBCASE("A string length within its bound but past the bytes left")
	{
		ByteWriter writer;
		writer.Write(uint32(200));
		writer.Write(uint32(0x41414141));
		MemoryByteReader reader(writer.View());
		String name;
		Result<> read = ReadWireString(reader, name, kMaxWireNameSize, "the workspace name");
		REQUIRE_FALSE(read.has_value());
		CHECK(read.error().Message().Contains("only 4 are left"));
		CHECK(name.Capacity() < 64);
	}

	SUBCASE("A string past the field's bound even when the bytes are there")
	{
		String long_name;
		long_name.Resize(kMaxWireNameSize + 1, 'n');
		UseWorkspaceRequest request;
		request.WorkspaceName = long_name;
		ByteWriter writer;
		request.Write(writer);
		Result<UseWorkspaceRequest> read = DecodeMessage<UseWorkspaceRequest>(writer.View());
		REQUIRE_FALSE(read.has_value());
		CHECK(read.error().Message().Contains("allowed"));
	}

	SUBCASE("A string that isn't UTF-8")
	{
		ByteWriter writer;
		writer.WriteString("bad\xFF");
		CHECK_FALSE(DecodeMessage<UseWorkspaceRequest>(writer.View()).has_value());
	}

	SUBCASE("Every truncation of a valid message fails")
	{
		ByteWriter writer;
		MakeHelloResponse().Write(writer);

		for (size_t size = 0; size < writer.Size(); ++size)
		{
			CAPTURE(size);
			CHECK_FALSE(DecodeMessage<HelloResponse>(writer.View().First(size)).has_value());
		}

		CHECK(DecodeMessage<HelloResponse>(writer.View()).has_value());
	}

	SUBCASE("Bytes past the last field fail")
	{
		ByteWriter writer;
		UseWorkspaceRequest request;
		request.WorkspaceName = "ws";
		request.Write(writer);
		writer.Write(uint8(0));
		Result<UseWorkspaceRequest> read = DecodeMessage<UseWorkspaceRequest>(writer.View());
		REQUIRE_FALSE(read.has_value());
		CHECK(read.error().Message().Contains("past its last field"));
	}

	SUBCASE("An unknown login method and a bad version range fail")
	{
		ByteWriter login;
		login.Write(uint8(7));
		login.WriteString("");
		login.WriteString("");
		login.WriteString("");
		CHECK_FALSE(DecodeMessage<LoginRequest>(login.View()).has_value());

		HelloRequest backwards;
		backwards.ProtocolVersion = 1;
		backwards.OldestProtocolVersion = 2;
		ByteWriter hello;
		backwards.Write(hello);
		CHECK_FALSE(DecodeMessage<HelloRequest>(hello.View()).has_value());
	}

	SUBCASE("A garbled message inside a good frame fails through ReceiveMessage")
	{
		MemoryFramePipe pipe;
		const uint8 garbage[] = {0xFF, 0xFF, 0xFF, 0x7F, 1, 2, 3};
		SendRawPayload(
			pipe.Server(),
			EMessageType::UseWorkspace,
			4,
			ConstByteView(reinterpret_cast<const std::byte*>(garbage), sizeof(garbage)));
		Result<UseWorkspaceResponse, RemoteError> response = ReceiveMessage<UseWorkspaceResponse>(pipe.Client(), 4);
		REQUIRE_FALSE(response.has_value());
		CHECK(response.error().Code() == EErrorCode::None);
	}

	SUBCASE("A huge element count is refused before reserving")
	{
		ByteWriter writer;
		writer.Write(uint32(1'000'000));
		writer.Write(uint64(0));
		MemoryByteReader reader(writer.View());
		Result<uint32> count = ReadWireCount(reader, 10'000'000, 8, "files");
		REQUIRE_FALSE(count.has_value());
		CHECK(count.error().Message().Contains("bytes left"));

		MemoryByteReader capped(writer.View());
		CHECK_FALSE(ReadWireCount(capped, 100, 0, "files").has_value());

		ByteWriter fits;
		fits.Write(uint32(2));
		fits.Write(uint64(0));
		fits.Write(uint64(0));
		MemoryByteReader fits_reader(fits.View());
		Result<uint32> two = ReadWireCount(fits_reader, 100, 8, "files");
		REQUIRE(two.has_value());
		CHECK(*two == 2);
	}

	SUBCASE("A bool that isn't 0 or 1")
	{
		const uint8 bytes[] = {2};
		MemoryByteReader reader(ConstByteView(reinterpret_cast<const std::byte*>(bytes), 1));
		bool value = false;
		CHECK_FALSE(ReadWireBool(reader, value, "the flag").has_value());
	}
}

TEST_CASE("Protocol versions agree on the newest both speak, or name the side to upgrade")
{
	Result<uint32, RemoteError> same = AgreeProtocolVersion(1, 1, 1, 1);
	REQUIRE(same.has_value());
	CHECK(*same == 1);

	Result<uint32, RemoteError> overlap = AgreeProtocolVersion(5, 3, 4, 2);
	REQUIRE(overlap.has_value());
	CHECK(*overlap == 4);

	Result<uint32, RemoteError> old_client = AgreeProtocolVersion(2, 1, 5, 3);
	REQUIRE_FALSE(old_client.has_value());
	CHECK(old_client.error().Code() == EErrorCode::ProtocolVersion);
	CHECK(old_client.error().Message().Contains("upgrade the client"));

	Result<uint32, RemoteError> old_server = AgreeProtocolVersion(6, 4, 3, 1);
	REQUIRE_FALSE(old_server.has_value());
	CHECK(old_server.error().Message().Contains("upgrade the server"));
}

TEST_CASE("Every message type has a name and sits in its group's range")
{
	const Enum<EMessageType>& types = GetEnum<EMessageType>();
	CHECK(types.Count() == 57);
	CHECK(IsKnownMessageType(EMessageType::Hello));
	CHECK(IsKnownMessageType(EMessageType::GetServerInfo));
	CHECK_FALSE(IsKnownMessageType(EMessageType::None));
	CHECK_FALSE(IsKnownMessageType(static_cast<EMessageType>(0x0104)));
	CHECK((std::to_underlying(EMessageType::Hello) >> 8) == 1);
	CHECK((std::to_underlying(EMessageType::CreateWorkspace) >> 8) == 2);
	CHECK((std::to_underlying(EMessageType::FileLog) >> 8) == 3);
	CHECK((std::to_underlying(EMessageType::ResolveRevisions) >> 8) == 3);
	CHECK((std::to_underlying(EMessageType::MoveFiles) >> 8) == 4);
	CHECK((std::to_underlying(EMessageType::UnlockFiles) >> 8) == 4);
	CHECK((std::to_underlying(EMessageType::ListPendingChanges) >> 8) == 5);
	CHECK((std::to_underlying(EMessageType::GetChunks) >> 8) == 6);
	CHECK((std::to_underlying(EMessageType::SubmitShelf) >> 8) == 7);
	CHECK((std::to_underlying(EMessageType::UnshelveFiles) >> 8) == 8);
	CHECK((std::to_underlying(EMessageType::RecordResolve) >> 8) == 9);
	CHECK((std::to_underlying(EMessageType::ScheduleResolve) >> 8) == 9);
	CHECK((std::to_underlying(EMessageType::SetTypeMap) >> 8) == 10);
	CHECK(GetEnum<EErrorCode>().Count() == 16);
}
