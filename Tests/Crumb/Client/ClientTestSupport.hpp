// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Process.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/CreateWorkspace.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Protocol/AdminMessages.hpp>
#include <Shared/ReportSkipped.hpp>
#include <Shared/TempPath.hpp>

#include <doctest/doctest.h>

#include <atomic>
#include <thread>
#include <utility>

namespace CR {

inline doctest::String ToTestText(StringView text)
{
	return doctest::String(text.Data(), static_cast<unsigned>(text.Size()));
}

inline constexpr StringView kTestDepot = "Game";
inline constexpr StringView kTestStream = "//Game/Main";

inline Optional<String> FindDaemonExecutable()
{
	Result<String> folder = GetExecutableFolder();

	if (!folder)
	{
		return {};
	}

#if CR_PLATFORM_WINDOWS
	const String path = JoinPath(folder->View(), "crumbd.exe");
#else
	const String path = JoinPath(folder->View(), "crumbd");
#endif

	if (!FileExists(path.View()))
	{
		return {};
	}

	return path;
}

class TestServer
{
public:
	TestServer() : mFolder("ClientServer", true) {}

	~TestServer()
	{
		Stop();
	}

	TestServer(const TestServer&) = delete;
	TestServer& operator=(const TestServer&) = delete;

	bool Start()
	{
		const Optional<String> daemon = FindDaemonExecutable();

		if (!daemon.HasValue())
		{
			ReportSkipped("crumbd is not built beside the test executable, so the end-to-end tests can't run");

			return false;
		}

		mRoot = mFolder.Sub("Root");
		Array<String> init_args;
		init_args.PushBack(String("init"));
		init_args.PushBack(String("-Root"));
		init_args.PushBack(mRoot);
		Result<ChildProcess> init = ChildProcess::Start(daemon->View(), Span<const String>(init_args.Data(), init_args.Size()));
		REQUIRE(init.has_value());
		String line;

		while (init->ReadLine(line))
		{
			const StringView trimmed = line.View().Trimmed();

			if (trimmed.Size() >= 32 && trimmed.Find(' ') == kInvalidIndex)
			{
				mToken = trimmed;
			}
		}

		const Result<int32> init_exit = init->Wait();
		REQUIRE(init_exit.has_value());
		REQUIRE(*init_exit == 0);
		REQUIRE(!mToken.IsEmpty());

		Array<String> serve_args;
		serve_args.PushBack(String("serve"));
		serve_args.PushBack(String("-Root"));
		serve_args.PushBack(mRoot);
		serve_args.PushBack(String("-Port"));
		serve_args.PushBack(String("0"));
		Result<ChildProcess> serve = ChildProcess::Start(daemon->View(), Span<const String>(serve_args.Data(), serve_args.Size()));
		REQUIRE(serve.has_value());
		mProcess = std::move(*serve);

		while (mPort == 0 && mProcess.ReadLine(line))
		{
			Keep(line.View());
			const size_t at = line.View().Find("on port ");

			if (at != kInvalidIndex)
			{
				uint32 port = 0;
				StringView digits = line.View().Substring(at + 8);
				size_t length = 0;

				while (length < digits.Size() && digits[length] >= '0' && digits[length] <= '9')
				{
					port = port * 10 + static_cast<uint32>(digits[length] - '0');
					++length;
				}

				mPort = static_cast<uint16>(port);
			}
		}

		REQUIRE(mPort != 0);
		mAddress = Format("127.0.0.1:{}", mPort);
		mDrain = std::thread([this]() {
			String drained;

			while (mProcess.ReadLine(drained))
			{
				Keep(drained.View());
			}
		});

		ClientResult<Connection> admin = Connect();
		REQUIRE(admin.has_value());
		CreateDepotRequest depot;
		depot.Name = kTestDepot;
		ClientResult<CreateDepotResponse> created = admin->Request<CreateDepotResponse>(depot);
		REQUIRE(created.has_value());
		REQUIRE(created->MainStreamRoot.View() == kTestStream);

		return true;
	}

	void Stop()
	{
		if (mProcess.IsRunning())
		{
			mProcess.Kill();
		}

		if (mDrain.joinable())
		{
			mDrain.join();
		}

		if (mProcess.IsRunning())
		{
			(void)mProcess.Wait();
		}
	}

	String IssueUserToken(StringView user_name) const
	{
		const Optional<String> daemon = FindDaemonExecutable();
		REQUIRE(daemon.HasValue());
		Array<String> args;
		args.PushBack(String("user"));
		args.PushBack(String("token"));
		args.PushBack(String(user_name));
		args.PushBack(String("-Root"));
		args.PushBack(mRoot);
		Result<ChildProcess> issue = ChildProcess::Start(daemon->View(), Span<const String>(args.Data(), args.Size()));
		REQUIRE(issue.has_value());
		String line;
		String token;

		while (issue->ReadLine(line))
		{
			const StringView trimmed = line.View().Trimmed();

			if (trimmed.Size() >= 32 && trimmed.Find(' ') == kInvalidIndex)
			{
				token = trimmed;
			}
		}

		const Result<int32> exit = issue->Wait();
		REQUIRE(exit.has_value());
		REQUIRE(*exit == 0);
		REQUIRE(!token.IsEmpty());

		return token;
	}

	ClientResult<Connection> Connect(StringView workspace_name = {}) const
	{
		return Connection::Open(mAddress.View(), mToken.View(), workspace_name);
	}

	Array<String> GetLog()
	{
		UniqueLock lock(mLogLock);

		return mLog;
	}

	StringView GetAddress() const
	{
		return mAddress.View();
	}

	StringView GetToken() const
	{
		return mToken.View();
	}

	String Sub(const char* name) const
	{
		return mFolder.Sub(name);
	}

private:
	void Keep(StringView line)
	{
		UniqueLock lock(mLogLock);
		mLog.PushBack(String(line));
	}

	TempPath mFolder;
	String mRoot;
	String mToken;
	String mAddress;
	uint16 mPort = 0;
	ChildProcess mProcess;
	std::thread mDrain;
	SpinLock mLogLock;
	Array<String> mLog;
};

struct TestWorkspace
{
	Workspace Local;
	Connection Session;
};

inline TestWorkspace CreateTestWorkspace(TestServer& server, StringView name, StringView root, ELineEndings line_endings = ELineEndings::LF)
{
	ClientResult<Connection> connection = server.Connect();
	REQUIRE(connection.has_value());

	CreateWorkspaceOptions options;
	options.Name = name;
	options.Stream = kTestStream;
	options.Root = root;
	options.LineEndings = line_endings;
	ClientResult<CreateWorkspaceResult> created = CreateWorkspace(*connection, options);

	if (!created)
	{
		FAIL(ToTestText(created.error().Message()));
	}

	REQUIRE(connection->UseWorkspace(name).has_value());
	Result<Workspace> opened = Workspace::Open(root);
	REQUIRE(opened.has_value());

	return TestWorkspace{std::move(*opened), std::move(*connection)};
}

inline ByteBuffer MakeNoiseBytes(uint64 size, uint64 seed)
{
	ByteBuffer bytes(static_cast<size_t>(size), false);
	uint64 state = seed * 0x9E3779B97F4A7C15ull + 1;

	for (size_t index = 0; index < bytes.Size(); index += 8)
	{
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		const size_t count = std::min<size_t>(8, bytes.Size() - index);

		for (size_t byte = 0; byte < count; ++byte)
		{
			bytes.Data()[index + byte] = static_cast<std::byte>((state >> (byte * 8)) & 0xFF);
		}
	}

	return bytes;
}

inline void WriteTestBytes(StringView path, ConstByteView bytes)
{
	const StringView folder = FolderOf(path);

	if (!folder.IsEmpty())
	{
		REQUIRE(CreateFolders(folder).has_value());
	}

	REQUIRE(WriteFileFlushed(path, bytes).has_value());
}

inline void WriteTestText(StringView path, StringView text)
{
	WriteTestBytes(path, ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size()));
}

inline ByteBuffer ReadTestBytes(StringView path)
{
	Result<ByteBuffer> bytes = ReadFileBytes(path);
	REQUIRE(bytes.has_value());

	return std::move(*bytes);
}

inline bool HaveSameBytes(const ByteBuffer& left, const ByteBuffer& right)
{
	return left.Size() == right.Size() && (left.Size() == 0 || std::memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

} // namespace CR
