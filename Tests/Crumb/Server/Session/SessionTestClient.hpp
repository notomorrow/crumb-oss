// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Format.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Net/NetPlatform.hpp>
#include <Core/Net/NetSocketTCP.hpp>
#include <Core/Time.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Protocol/AdminMessages.hpp>
#include <Crumb/Common/Protocol/ContentMessages.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/PendingChangeMessages.hpp>
#include <Crumb/Common/Protocol/ResolveMessages.hpp>
#include <Crumb/Common/Protocol/SessionMessages.hpp>
#include <Crumb/Common/Protocol/SocketFrameStream.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>
#include <Crumb/Common/Protocol/WorkspaceMessages.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/Server.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Shared/TempPath.hpp>

#include <algorithm>

#include <utility>

namespace CR {



struct SessionTestServer
{
	TempPath Root{"Session", true};
	ServerRootInfo Info;
	Server Instance;

	Result<> Start(bool make_depot = true);

	
	Result<String> AddUser(StringView name);

	CR_FORCEINLINE uint16 Port() const
	{
		return Instance.GetPort();
	}
};





struct SessionTestContent
{
	ByteBuffer Bytes;
	ChunkedContent Content;
	Array<EncodedChunk> Encoded;
};


SessionTestContent MakeSessionContent(ByteBuffer bytes, uint32 chunk_size = 1024 * 1024);


ByteBuffer SessionTextBytes(StringView text);



class SessionTestClient
{
public:
	
	Result<> Connect(uint16 port);

	
	Result<LoginResponse, RemoteError> ConnectAndLogin(uint16 port, StringView token);

	
	Result<> ConnectToWorkspace(uint16 port, StringView token, StringView workspace);

	
	template <IsMessage T>
	Result<uint64> Send(const T& request)
	{
		const uint64 request_id = mNextRequestId++;
		CR_TRY(SendMessage(Stream(), request_id, request));

		return request_id;
	}

	
	template <IsMessage TResponse, IsMessage TRequest>
	Result<TResponse, RemoteError> Call(const TRequest& request)
	{
		Result<uint64> request_id = Send(request);

		if (!request_id.has_value())
		{
			return RemoteError(std::move(request_id.error()));
		}

		return ReceiveMessage<TResponse>(Stream(), *request_id);
	}

	
	template <IsMessage TResponse, IsMessage TRequest>
	Result<Array<TResponse>, RemoteError> CallStream(const TRequest& request)
	{
		Result<uint64> request_id = Send(request);

		if (!request_id.has_value())
		{
			return RemoteError(std::move(request_id.error()));
		}

		Array<TResponse> frames;
		CR_TRY(ReceiveMessageStream<TResponse>(Stream(), *request_id, [&frames](TResponse&& frame) -> Result<> {
			frames.PushBack(std::move(frame));

			return {};
		}));

		return frames;
	}

	Result<HelloResponse, RemoteError> Hello(uint32 newest = kProtocolVersion, uint32 oldest = kOldestProtocolVersion);

	Result<LoginResponse, RemoteError> Login(StringView token);

	Result<CreateWorkspaceResponse, RemoteError> CreateWorkspace(StringView name, StringView stream = "//Game/Main");

	Result<UseWorkspaceResponse, RemoteError> UseWorkspace(StringView name);

	
	Result<OpenFilesResponse, RemoteError> OpenForAdd(Span<const String> paths);

	
	Result<OpenFilesResponse, RemoteError> OpenFiles(
		EFileAction action,
		const Array<String>& paths,
		ChangeId base = {},
		PendingChangeId change = kDefaultPendingChange,
		Optional<FileType> type = {});

	
	Result<CommitSubmitResponse, RemoteError> BeginAndCommit(const SubmitPlan& plan, Span<const SessionTestContent* const> contents);

	Result<CommitSubmitResponse, RemoteError> BeginAndCommit(
		const SubmitPlan& plan,
		const Array<const SessionTestContent*>& contents)
	{
		return BeginAndCommit(plan, Span<const SessionTestContent* const>(contents.Data(), contents.Size()));
	}

	
	Result<BeginSubmitResult, RemoteError> BeginSubmit(const SubmitPlan& plan);

	
	
	Result<uint32, RemoteError> PutMissing(const SessionTestContent& content, Span<const ContentHash> missing);

	Result<CommitSubmitResponse, RemoteError> CommitSubmit(const UUID& key, PendingChangeId change = kDefaultPendingChange);

	
	Result<CommitSubmitResponse, RemoteError> SubmitFiles(
		Span<const String> paths,
		Span<const SessionTestContent* const> contents,
		StringView description);

	
	Result<ByteBuffer, RemoteError> FetchContent(const ContentHash& id);

	
	Result<> SendRaw(ConstByteView bytes);

	
	bool WaitClosed(uint32 timeout_ms);

	CR_FORCEINLINE SocketFrameStream& Stream()
	{
		return *mStream;
	}

	void Close();

private:
	Optional<SocketFrameStream> mStream;
	uint64 mNextRequestId = 1;
};



SubmitFile MakeSessionSubmitFile(const OpenedRecord& record, const SessionTestContent* content);


SubmitPlan MakeSessionAddPlan(Span<const String> paths, Span<const SessionTestContent* const> contents, StringView description);

inline Result<> SessionTestServer::Start(bool make_depot)
{
	CR_TRY_ASSIGN(Info, InitServerRoot(Root.View(), "admin"));

	if (make_depot)
	{
		Depot depot;
		CR_TRY(depot.Open(Root.View()));
		CR_TRY(depot.CreateDepot("Game"));
		depot.Close();
	}

	ServerSettings settings;
	settings.Root = Root.Path();

	return Instance.Start(settings);
}

inline Result<String> SessionTestServer::AddUser(StringView name)
{
	Depot depot;
	CR_TRY(depot.Open(Root.View(), 1));
	CR_TRY(depot.CreateUser(name, ""));
	Result<String> token = IssueUserToken(depot, name);
	depot.Close();

	return token;
}

inline SessionTestContent MakeSessionContent(ByteBuffer bytes, uint32 chunk_size)
{
	SessionTestContent content;
	content.Content.Id = HashContent(bytes.ToByteView());
	content.Content.Size = bytes.Size();
	uint64 offset = 0;

	do
	{
		const uint32 size = static_cast<uint32>(std::min<uint64>(chunk_size, bytes.Size() - offset));
		const ConstByteView chunk_bytes(bytes.Data() + offset, size);
		ContentChunk& chunk = content.Content.Chunks.EmplaceBack();
		chunk.Hash = HashContent(chunk_bytes);
		chunk.Offset = offset;
		chunk.Size = size;
		Result<EncodedChunk> encoded = EncodeChunk(chunk_bytes);
		content.Encoded.PushBack(encoded.has_value() ? std::move(*encoded) : EncodedChunk());
		offset += size;
	} while (offset < bytes.Size());

	content.Bytes = std::move(bytes);

	return content;
}

inline ByteBuffer SessionTextBytes(StringView text)
{
	return ByteBuffer(ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size()));
}

inline Result<> SessionTestClient::Connect(uint16 port)
{
	NetSocketTCP socket;
	CR_TRY(socket.Connect(NetAddress(htonl(INADDR_LOOPBACK), port)));
	mStream.Emplace(std::move(socket));

	return {};
}

inline Result<LoginResponse, RemoteError> SessionTestClient::ConnectAndLogin(uint16 port, StringView token)
{
	CR_TRY(Connect(port));
	CR_TRY(Hello());

	return Login(token);
}

inline Result<> SessionTestClient::ConnectToWorkspace(uint16 port, StringView token, StringView workspace)
{
	CR_TRY(ConnectAndLogin(port, token));
	CR_TRY(UseWorkspace(workspace));

	return {};
}

inline Result<HelloResponse, RemoteError> SessionTestClient::Hello(uint32 newest, uint32 oldest)
{
	HelloRequest hello;
	hello.ProtocolVersion = newest;
	hello.OldestProtocolVersion = oldest;

	return Call<HelloResponse>(hello);
}

inline Result<LoginResponse, RemoteError> SessionTestClient::Login(StringView token)
{
	LoginRequest login;
	login.Method = ELoginMethod::Token;
	login.Token = token;

	return Call<LoginResponse>(login);
}

inline Result<CreateWorkspaceResponse, RemoteError> SessionTestClient::CreateWorkspace(StringView name, StringView stream)
{
	CreateWorkspaceRequest create;
	create.Workspace.Name = name;
	create.Workspace.Host = "test-host";
	create.Workspace.Root = Format("/work/{}", name);
	create.Workspace.Stream = stream;
	create.Workspace.View.PushBack("...");

	return Call<CreateWorkspaceResponse>(create);
}

inline Result<UseWorkspaceResponse, RemoteError> SessionTestClient::UseWorkspace(StringView name)
{
	UseWorkspaceRequest use;
	use.WorkspaceName = name;

	return Call<UseWorkspaceResponse>(use);
}

inline Result<OpenFilesResponse, RemoteError> SessionTestClient::OpenForAdd(Span<const String> paths)
{
	OpenFilesRequest open;
	open.Action = EFileAction::Add;

	for (const String& path : paths)
	{
		OpenFileEntry& entry = open.Files.EmplaceBack();
		entry.StreamPath = path;
		entry.Type = FileType{};
	}

	return Call<OpenFilesResponse>(open);
}

inline Result<OpenFilesResponse, RemoteError> SessionTestClient::OpenFiles(
	EFileAction action,
	const Array<String>& paths,
	ChangeId base,
	PendingChangeId change,
	Optional<FileType> type)
{
	OpenFilesRequest open;
	open.Action = action;
	open.Change = change;

	for (const String& path : paths)
	{
		OpenFileEntry& entry = open.Files.EmplaceBack();
		entry.StreamPath = path;
		entry.BaseChange = base;

		if (type.HasValue())
		{
			entry.Type = *type;
			entry.bTypeFromUser = true;
		}
	}

	return Call<OpenFilesResponse>(open);
}

inline Result<CommitSubmitResponse, RemoteError> SessionTestClient::BeginAndCommit(
	const SubmitPlan& plan,
	Span<const SessionTestContent* const> contents)
{
	CR_TRY_ASSIGN(const BeginSubmitResult begun, BeginSubmit(plan));

	for (const SessionTestContent* content : contents)
	{
		CR_TRY(PutMissing(*content, begun.Missing));
	}

	return CommitSubmit(plan.SubmitKey, plan.Change);
}

inline Result<BeginSubmitResult, RemoteError> SessionTestClient::BeginSubmit(const SubmitPlan& plan)
{
	const uint64 request_id = mNextRequestId++;
	CR_TRY(SendBeginSubmit(Stream(), request_id, plan));

	return ReceiveBeginSubmitResponse(Stream(), request_id);
}

inline Result<uint32, RemoteError> SessionTestClient::PutMissing(const SessionTestContent& content, Span<const ContentHash> missing)
{
	Array<WireChunk> chunks;

	for (size_t index = 0; index < content.Content.Chunks.Size(); ++index)
	{
		const ContentChunk& chunk = content.Content.Chunks[index];

		if (std::find(missing.begin(), missing.end(), chunk.Hash) == missing.end())
		{
			continue;
		}

		WireChunk& wire = chunks.EmplaceBack();
		wire.Hash = chunk.Hash;
		wire.Codec = content.Encoded[index].Codec;
		wire.Size = chunk.Size;
		wire.Bytes = ByteBuffer(content.Encoded[index].Bytes.ToByteView());
	}

	uint32 stored = 0;

	for (Array<WireChunk>& batch : PackChunkBatches(std::move(chunks)))
	{
		PutChunksRequest put;
		put.Chunks = std::move(batch);
		CR_TRY_ASSIGN(const PutChunksResponse response, Call<PutChunksResponse>(put));
		stored += response.StoredCount;
	}

	return stored;
}

inline Result<CommitSubmitResponse, RemoteError> SessionTestClient::CommitSubmit(const UUID& key, PendingChangeId change)
{
	CommitSubmitRequest commit;
	commit.SubmitKey = key;
	commit.Change = change;

	return Call<CommitSubmitResponse>(commit);
}

inline Result<CommitSubmitResponse, RemoteError> SessionTestClient::SubmitFiles(
	Span<const String> paths,
	Span<const SessionTestContent* const> contents,
	StringView description)
{
	CR_TRY(OpenForAdd(paths));
	const SubmitPlan plan = MakeSessionAddPlan(paths, contents, description);
	CR_TRY_ASSIGN(const BeginSubmitResult begun, BeginSubmit(plan));

	for (const SessionTestContent* content : contents)
	{
		CR_TRY(PutMissing(*content, begun.Missing));
	}

	return CommitSubmit(plan.SubmitKey);
}

inline Result<ByteBuffer, RemoteError> SessionTestClient::FetchContent(const ContentHash& id)
{
	const uint64 lists_id = mNextRequestId++;
	GetChunkListsRequest lists;
	lists.Contents.PushBack(id);
	CR_TRY(SendMessage(Stream(), lists_id, lists));
	CR_TRY_ASSIGN(const Array<ChunkedContent> contents, ReceiveChunkLists(Stream(), lists_id));

	if (contents.Size() != 1)
	{
		return RemoteError(CR_MAKE_ERROR("{} chunk lists came for one content", contents.Size()));
	}

	const ChunkedContent& content = contents[0];
	GetChunksRequest get;

	for (const ContentChunk& chunk : content.Chunks)
	{
		get.Hashes.PushBack(chunk.Hash);
	}

	CR_TRY_ASSIGN(const Array<GetChunksResponse> frames, CallStream<GetChunksResponse>(get));
	Array<ByteBuffer> decoded;
	Array<ContentHash> decoded_hashes;

	for (const GetChunksResponse& frame : frames)
	{
		for (const WireChunk& chunk : frame.Chunks)
		{
			CR_TRY_ASSIGN(ByteBuffer bytes, DecodeChunk(chunk.Codec, chunk.Bytes.ToByteView(), chunk.Size, chunk.Hash));
			decoded.PushBack(std::move(bytes));
			decoded_hashes.PushBack(chunk.Hash);
		}
	}

	ByteBuffer whole(content.Size, false);

	for (const ContentChunk& chunk : content.Chunks)
	{
		const auto found = std::find(decoded_hashes.begin(), decoded_hashes.end(), chunk.Hash);

		if (found == decoded_hashes.end())
		{
			return RemoteError(CR_MAKE_ERROR("The chunk {} never came", chunk.Hash));
		}

		const ByteBuffer& bytes = decoded[static_cast<size_t>(found - decoded_hashes.begin())];
		Memory::Copy(whole.Data() + chunk.Offset, bytes.Data(), bytes.Size());
	}

	if (HashContent(whole.ToByteView()) != id)
	{
		return RemoteError(CR_MAKE_ERROR("The reassembled content doesn't hash to {}", id));
	}

	return whole;
}

inline Result<> SessionTestClient::SendRaw(ConstByteView bytes)
{
	return Stream().WriteAll(bytes);
}

inline bool SessionTestClient::WaitClosed(uint32 timeout_ms)
{
	const uint64 start = NowMilliseconds();

	while (NowMilliseconds() - start < timeout_ms)
	{
		Result<bool> readable = Stream().Socket().WaitReadable(50);

		if (!readable.has_value())
		{
			return true;
		}

		if (!*readable)
		{
			continue;
		}

		std::byte buffer[4096];
		Result<size_t> count = Stream().Socket().Receive(ByteView(buffer, sizeof(buffer)));

		if (!count.has_value() || *count == 0)
		{
			return true;
		}
	}

	return false;
}

inline void SessionTestClient::Close()
{
	if (mStream.HasValue())
	{
		mStream->Socket().Close();
	}
}

inline SubmitFile MakeSessionSubmitFile(const OpenedRecord& record, const SessionTestContent* content)
{
	SubmitFile file;
	file.Record.StreamPath = record.StreamPath;
	file.Record.Action = record.Action;
	file.Record.BaseChange = record.BaseChange;
	file.Record.Type = record.Type;
	file.Record.MoveSource = record.MoveSource;

	if (content != nullptr)
	{
		file.Record.ContentId = content->Content.Id;
		file.Record.Size = content->Content.Size;
		file.Chunks = content->Content.Chunks;
	}

	return file;
}

inline SubmitPlan MakeSessionAddPlan(Span<const String> paths, Span<const SessionTestContent* const> contents, StringView description)
{
	SubmitPlan plan;
	plan.SubmitKey = UUID();
	plan.Description = description;

	for (size_t index = 0; index < paths.Size(); ++index)
	{
		SubmitFile& file = plan.Files.EmplaceBack();
		file.Record.StreamPath = paths[index];
		file.Record.Action = EFileAction::Add;
		file.Record.ContentId = contents[index]->Content.Id;
		file.Record.Size = contents[index]->Content.Size;
		file.Chunks = contents[index]->Content.Chunks;
	}

	return plan;
}

} // namespace CR
