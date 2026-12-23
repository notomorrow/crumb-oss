// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Core/Args/Arg.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Time.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Daemon/BackupApplet.hpp>
#include <Crumb/Daemon/DepotApplet.hpp>
#include <Crumb/Daemon/GcApplet.hpp>
#include <Crumb/Daemon/InitApplet.hpp>
#include <Crumb/Daemon/ObliterateApplet.hpp>
#include <Crumb/Daemon/PermissionsApplet.hpp>
#include <Crumb/Daemon/ReportApplet.hpp>
#include <Crumb/Daemon/ServeApplet.hpp>
#include <Crumb/Daemon/TypeMapApplet.hpp>
#include <Crumb/Daemon/UserApplet.hpp>
#include <Crumb/Daemon/VerifyApplet.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>
#include <Shared/TempPath.hpp>

#include <csignal>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#if CR_PLATFORM_WINDOWS
#	include <io.h>
#else
#	include <unistd.h>
#endif

using namespace CR;

namespace {



struct ScopedArgReset
{
	ScopedArgReset()
	{
		ResetArgs();
	}

	~ScopedArgReset()
	{
		ResetArgs();
	}
};




struct CommandRun
{
	int ExitCode = -1;
	String Output;
};

#if CR_PLATFORM_WINDOWS
int GetDescriptor(std::FILE* file)
{
	return _fileno(file);
}

int DuplicateDescriptor(int descriptor)
{
	return _dup(descriptor);
}

void ReplaceDescriptor(int source, int target)
{
	(void)_dup2(source, target);
}

void CloseDescriptor(int descriptor)
{
	(void)_close(descriptor);
}
#else
int GetDescriptor(std::FILE* file)
{
	return fileno(file);
}

int DuplicateDescriptor(int descriptor)
{
	return dup(descriptor);
}

void ReplaceDescriptor(int source, int target)
{
	(void)dup2(source, target);
}

void CloseDescriptor(int descriptor)
{
	(void)close(descriptor);
}
#endif


class ScopedRedirect
{
public:
	ScopedRedirect(std::FILE* stream, const String& path, const char* mode)
		: mpStream(stream), mpFile(OpenFile(path, mode))
	{
		REQUIRE(mpFile != nullptr);
		std::fflush(mpStream);
		mSaved = DuplicateDescriptor(GetDescriptor(mpStream));
		ReplaceDescriptor(GetDescriptor(mpFile), GetDescriptor(mpStream));
		std::clearerr(mpStream);
	}

	~ScopedRedirect()
	{
		std::fflush(mpStream);
		ReplaceDescriptor(mSaved, GetDescriptor(mpStream));
		CloseDescriptor(mSaved);
		std::fclose(mpFile);
		std::clearerr(mpStream);
	}

	ScopedRedirect(const ScopedRedirect&) = delete;
	ScopedRedirect& operator=(const ScopedRedirect&) = delete;

private:
	static std::FILE* OpenFile(const String& path, const char* mode)
	{
#if CR_PLATFORM_WINDOWS
		std::FILE* file = nullptr;

		return fopen_s(&file, path.CStr(), mode) == 0 ? file : nullptr;
#else
		return std::fopen(path.CStr(), mode);
#endif
	}

	std::FILE* mpStream = nullptr;
	std::FILE* mpFile = nullptr;
	int mSaved = -1;
};


CommandRun RunDaemonWithInput(std::initializer_list<const char*> words, StringView stdin_text)
{
	ScopedArgReset reset;
	Array<const char*> argv;
	argv.PushBack("crumbd");

	for (const char* word : words)
	{
		argv.PushBack(word);
	}

	CommandRun run;
	TempPath capture("DaemonOutput");
	TempPath input_file("DaemonInput");

	{
		ScopedRedirect output(stdout, capture.Path(), "w");
		Optional<ScopedRedirect> input;

		if (!stdin_text.IsEmpty())
		{
			std::ofstream writer(input_file.Path().CStr(), std::ios::binary | std::ios::trunc);
			writer.write(stdin_text.Data(), static_cast<std::streamsize>(stdin_text.Size()));
			writer.close();
			input.Emplace(stdin, input_file.Path(), "r");
		}

		run.ExitCode = RunApplet({}, static_cast<int>(argv.Size()), argv.Data());
	}

	std::ifstream captured(capture.Path().CStr());
	const std::string text((std::istreambuf_iterator<char>(captured)), std::istreambuf_iterator<char>());
	run.Output = StringView(text.data(), text.size());

	return run;
}


CommandRun RunDaemon(std::initializer_list<const char*> words)
{
	return RunDaemonWithInput(words, {});
}


String LastLine(StringView text)
{
	const StringView trimmed = text.Trimmed();
	const size_t newline = trimmed.FindLast('\n');

	return newline == kInvalidIndex ? String(trimmed) : String(trimmed.Substring(newline + 1));
}


void WriteTextFile(const String& path, StringView text)
{
	std::ofstream output(path.CStr(), std::ios::binary | std::ios::trunc);
	output.write(text.Data(), static_cast<std::streamsize>(text.Size()));
}

} // namespace

TEST_CASE("Each crumbd command word finds its applet")
{
	CHECK(FindApplet("init") == &GetAppletInfo<Daemon::InitApplet>());
	CHECK(FindApplet("serve") == &GetAppletInfo<Daemon::ServeApplet>());
	CHECK(FindApplet("depot") == &GetAppletInfo<Daemon::DepotApplet>());
	CHECK(FindApplet("user") == &GetAppletInfo<Daemon::UserApplet>());
	CHECK(FindApplet("typemap") == &GetAppletInfo<Daemon::TypeMapApplet>());
	CHECK(FindApplet("permissions") == &GetAppletInfo<Daemon::PermissionsApplet>());
	CHECK(FindApplet("verify") == &GetAppletInfo<Daemon::VerifyApplet>());
	CHECK(FindApplet("gc") == &GetAppletInfo<Daemon::GcApplet>());
	CHECK(FindApplet("backup") == &GetAppletInfo<Daemon::BackupApplet>());
	CHECK(FindApplet("obliterate") == &GetAppletInfo<Daemon::ObliterateApplet>());
	CHECK(FindApplet("report") == &GetAppletInfo<Daemon::ReportApplet>());
}

TEST_CASE("crumbd init, depot create, user create and user token work on a root's database")
{
	TempPath root("DaemonRoot", true);
	const String root_path = root.Sub("Server");

	CHECK(RunDaemon({"init"}).ExitCode == 1);

	const CommandRun init = RunDaemon({"init", "-Root", root_path.CStr(), "-Admin", "boss"});
	REQUIRE(init.ExitCode == 0);
	const String admin_token = LastLine(init.Output.View());
	CHECK(admin_token.Size() == 64);
	CHECK(RunDaemon({"init", "-Root", root_path.CStr()}).ExitCode == 1);

	const CommandRun depot_run = RunDaemon({"depot", "create", "Game", "-Root", root_path.CStr()});
	CHECK(depot_run.ExitCode == 0);
	CHECK(depot_run.Output.Contains("//Game/Main"));
	CHECK(RunDaemon({"depot", "create", "Game", "-Root", root_path.CStr()}).ExitCode == 1);
	CHECK(RunDaemon({"depot", "remove", "Game", "-Root", root_path.CStr()}).ExitCode == 1);
	CHECK(RunDaemon({"depot", "create", "-Root", root_path.CStr()}).ExitCode == 1);
	CHECK(RunDaemon({"depot", "create", "Game"}).ExitCode == 1);

	CHECK(RunDaemon({"user", "create", "bob", "-Root", root_path.CStr()}).ExitCode == 0);
	const CommandRun token_run = RunDaemon({"user", "token", "bob", "-Root", root_path.CStr()});
	REQUIRE(token_run.ExitCode == 0);
	const String bob_token = LastLine(token_run.Output.View());
	CHECK(RunDaemon({"user", "token", "nobody", "-Root", root_path.CStr()}).ExitCode == 1);

	Depot depot;
	REQUIRE(depot.Open(root_path.View()).has_value());
	CHECK(depot.FindStream("//Game/Main").has_value());
	DepotResult<UserId> admin = depot.ValidateToken(admin_token.View());
	REQUIRE(admin.has_value());
	CHECK(depot.GetUser(*admin)->Name == "boss");
	DepotResult<UserId> bob = depot.ValidateToken(bob_token.View());
	REQUIRE(bob.has_value());
	CHECK(depot.GetUser(*bob)->Name == "bob");
	depot.Close();
}

TEST_CASE("crumbd depot create and user token work while a server runs on the root")
{
	SessionTestServer server;
	REQUIRE(server.Start(false).has_value());
	const String root_path = server.Root.Path();

	SessionTestClient admin;
	REQUIRE(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	CHECK(admin.CreateWorkspace("early", "//Tools/Main").error().Code() == EErrorCode::NotFound);

	REQUIRE(RunDaemon({"depot", "create", "Tools", "-Root", root_path.CStr()}).ExitCode == 0);
	REQUIRE(RunDaemon({"user", "create", "erin", "-Root", root_path.CStr()}).ExitCode == 0);
	const CommandRun token_run = RunDaemon({"user", "token", "erin", "-Root", root_path.CStr()});
	REQUIRE(token_run.ExitCode == 0);

	Result<GetServerInfoResponse, RemoteError> info = admin.Call<GetServerInfoResponse>(GetServerInfoRequest{});
	REQUIRE(info.has_value());
	REQUIRE(info->Streams.Size() == 1);
	CHECK(info->Streams[0] == "//Tools/Main");
	CHECK(admin.CreateWorkspace("tools-ws", "//Tools/Main").has_value());

	SessionTestClient erin;
	Result<LoginResponse, RemoteError> login = erin.ConnectAndLogin(server.Port(), LastLine(token_run.Output.View()).View());
	REQUIRE(login.has_value());
	CHECK(login->UserName == "erin");
	REQUIRE(erin.CreateWorkspace("erin-ws", "//Tools/Main").has_value());
	REQUIRE(erin.UseWorkspace("erin-ws").has_value());

	const SessionTestContent content = MakeSessionContent(SessionTextBytes("tool source"));
	Array<String> paths;
	paths.PushBack("Tool.cpp");
	const SessionTestContent* contents[] = {&content};
	Result<CommitSubmitResponse, RemoteError> committed = erin.SubmitFiles(paths, contents, "While the CLI changed things");
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{1});
}

#if !CR_PLATFORM_WINDOWS
TEST_CASE("crumbd serve runs a server until SIGINT and then stops cleanly")
{
	SessionTestServer prepared;
	REQUIRE(prepared.Start().has_value());
	prepared.Instance.Stop();
	const String root_path = prepared.Root.Path();

	int exit_code = -1;
	std::thread serving([&exit_code, &root_path]() {
		exit_code = RunDaemon({"serve", "-Root", root_path.CStr(), "-Port", "0"}).ExitCode;
	});

	const uint64 start = NowMilliseconds();

	while (Daemon::GetServingPort() == 0 && NowMilliseconds() - start < 5000)
	{
		ThreadSleep(10);
	}

	const uint16 port = Daemon::GetServingPort();
	CHECK(port != 0);

	if (port != 0)
	{
		SessionTestClient client;
		Result<LoginResponse, RemoteError> login = client.ConnectAndLogin(port, prepared.Info.AdminToken.View());
		CHECK(login.has_value());
		std::raise(SIGINT);
		CHECK(client.WaitClosed(3000));
	}

	serving.join();
	CHECK(exit_code == 0);
	CHECK(Daemon::GetServingPort() == 0);
}
#endif

TEST_CASE("crumbd typemap prints and replaces the type map, and the server types new files by it")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	const String root_path = server.Root.Path();
	TempPath files("DaemonTypeMap", true);
	const String map_path = files.Sub("TypeMap.cdf");
	const String bad_path = files.Sub("Bad.cdf");

	const CommandRun empty = RunDaemon({"typemap", "-Root", root_path.CStr()});
	REQUIRE(empty.ExitCode == 0);
	CHECK(empty.Output.Contains("TypeMap = {"));
	CHECK(!empty.Output.Contains("//"));
	CHECK(RunDaemon({"typemap"}).ExitCode == 1);

	WriteTextFile(
		map_path,
		"TypeMap = {\n"
		"\t\"//.../*.cdf\" = \"Text\"\n"
		"\t\"//.../*.level\" = \"Binary+Exclusive\"\n"
		"\t\"//Game/.../Bake/...\" = \"Binary+KeepHead=4\"\n"
		"}\n");
	const CommandRun replaced = RunDaemon({"typemap", "-Root", root_path.CStr(), "-File", map_path.CStr()});
	REQUIRE(replaced.ExitCode == 0);
	CHECK(replaced.Output.Contains("\"//.../*.level\" = \"Binary\""));
	CHECK(replaced.Output.Contains("KeepHead=4"));

	const CommandRun shown = RunDaemon({"typemap", "-Root", root_path.CStr()});
	REQUIRE(shown.ExitCode == 0);
	CHECK(shown.Output == replaced.Output);

	WriteTextFile(map_path, shown.Output.View());
	const CommandRun round_trip = RunDaemon({"typemap", "-Root", root_path.CStr(), "-File", map_path.CStr()});
	CHECK(round_trip.ExitCode == 0);
	CHECK(round_trip.Output == shown.Output);

	WriteTextFile(bad_path, "TypeMap = {\n\t\"Relative/*.txt\" = \"Text\"\n}\n");
	CHECK(RunDaemon({"typemap", "-Root", root_path.CStr(), "-File", bad_path.CStr()}).ExitCode == 1);
	WriteTextFile(bad_path, "TypeMap = {\n\t\"//.../*.txt\" = \"Sideways\"\n}\n");
	CHECK(RunDaemon({"typemap", "-Root", root_path.CStr(), "-File", bad_path.CStr()}).ExitCode == 1);
	WriteTextFile(bad_path, "Other = { }\n");
	CHECK(RunDaemon({"typemap", "-Root", root_path.CStr(), "-File", bad_path.CStr()}).ExitCode == 1);
	const String missing_path = files.Sub("Missing.cdf");
	CHECK(RunDaemon({"typemap", "-Root", root_path.CStr(), "-File", missing_path.CStr()}).ExitCode == 1);
	CHECK(RunDaemon({"typemap", "-Root", root_path.CStr()}).Output == shown.Output);

	SessionTestClient client;
	REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(client.CreateWorkspace("ws").has_value());
	REQUIRE(client.UseWorkspace("ws").has_value());
	OpenFilesRequest open;
	open.Action = EFileAction::Add;
	open.Files.EmplaceBack().StreamPath = "Maps/One.level";
	open.Files.EmplaceBack().StreamPath = "Notes.txt";
	Result<OpenFilesResponse, RemoteError> opened = client.Call<OpenFilesResponse>(open);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Files.Size() == 2);
	CHECK(opened->Files[0].Type == FileType::Default(EFileTypeBase::Binary));
	CHECK(opened->Files[0].Type.HasFlag(EFileTypeFlags::Exclusive));
	CHECK(opened->Files[1].Type == FileType{});
}

TEST_CASE("crumbd user disable refuses the user's logins and tokens")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	const String root_path = server.Root.Path();

	REQUIRE(RunDaemon({"user", "create", "mallory", "-Root", root_path.CStr()}).ExitCode == 0);
	const CommandRun token_run = RunDaemon({"user", "token", "mallory", "-Root", root_path.CStr()});
	REQUIRE(token_run.ExitCode == 0);
	const String token = LastLine(token_run.Output.View());

	SessionTestClient before;
	CHECK(before.ConnectAndLogin(server.Port(), token.View()).has_value());

	const CommandRun disabled = RunDaemon({"user", "disable", "Mallory", "-Root", root_path.CStr()});
	CHECK(disabled.ExitCode == 0);
	CHECK(disabled.Output.Contains("mallory"));
	CHECK(RunDaemon({"user", "disable", "nobody", "-Root", root_path.CStr()}).ExitCode == 1);
	CHECK(RunDaemon({"user", "disable", "-Root", root_path.CStr()}).ExitCode == 1);

	SessionTestClient after;
	Result<LoginResponse, RemoteError> refused = after.ConnectAndLogin(server.Port(), token.View());
	REQUIRE(!refused.has_value());
	CHECK(refused.error().Code() == EErrorCode::Unauthenticated);

	SessionTestClient admin;
	CHECK(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
}

TEST_CASE("crumbd permissions prints, replaces and enforces path permissions on a running server")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	const String root_path = server.Root.Path();
	TempPath files("DaemonPermissions", true);
	const String perm_path = files.Sub("Permissions.cdf");
	const String bad_path = files.Sub("Bad.cdf");

	const CommandRun initial = RunDaemon({"permissions", "-Root", root_path.CStr()});
	REQUIRE(initial.ExitCode == 0);
	CHECK(initial.Output.Contains("Permissions = ["));
	CHECK(initial.Output.Contains("Level = \"Admin\""));
	CHECK(RunDaemon({"permissions"}).ExitCode == 1);

	// Admin submits both a public file and a secret file.
	SessionTestClient admin;
	REQUIRE(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(admin.CreateWorkspace("admin-ws").has_value());
	REQUIRE(admin.UseWorkspace("admin-ws").has_value());

	const SessionTestContent pub_content = MakeSessionContent(SessionTextBytes("public notes"));
	const SessionTestContent sec_content = MakeSessionContent(SessionTextBytes("top secret"));
	Array<String> pub_paths;
	pub_paths.PushBack("Public/Notes.txt");
	const SessionTestContent* pub_ptrs[] = {&pub_content};
	REQUIRE(admin.SubmitFiles(pub_paths, pub_ptrs, "add public").has_value());

	Array<String> sec_paths;
	sec_paths.PushBack("Secret/Key.pem");
	const SessionTestContent* sec_ptrs[] = {&sec_content};
	REQUIRE(admin.SubmitFiles(sec_paths, sec_ptrs, "add secret").has_value());

	// Create bob and restrict him: Read on //Game/Main/..., None on //Game/Main/Secret/...
	Result<String> bob_token = server.AddUser("bob");
	REQUIRE(bob_token.has_value());

	WriteTextFile(
		perm_path,
		"Permissions = [\n"
		"\t{ User = \"admin\", Level = \"Admin\", Pattern = \"//...\" }\n"
		"\t{ User = \"bob\", Level = \"Read\", Pattern = \"//Game/Main/...\" }\n"
		"\t{ User = \"bob\", Level = \"None\", Pattern = \"//Game/Main/Secret/...\" }\n"
		"]\n");

	const CommandRun replaced = RunDaemon({"permissions", "-Root", root_path.CStr(), "-File", perm_path.CStr()});
	REQUIRE(replaced.ExitCode == 0);
	CHECK(replaced.Output.Contains("User = \"bob\""));
	CHECK(replaced.Output.Contains("//Game/Main/Secret/..."));

	// Round-trip formatted output cleanly.
	WriteTextFile(perm_path, replaced.Output.View());
	const CommandRun round_trip = RunDaemon({"permissions", "-Root", root_path.CStr(), "-File", perm_path.CStr()});
	CHECK(round_trip.ExitCode == 0);
	CHECK(round_trip.Output == replaced.Output);

	// Bad permissions files are refused and leave stored permissions unchanged.
	WriteTextFile(bad_path, "Permissions = [ { User = \"bob\", Level = \"Owner\", Pattern = \"//...\" } ]\n");
	CHECK(RunDaemon({"permissions", "-Root", root_path.CStr(), "-File", bad_path.CStr()}).ExitCode == 1);
	WriteTextFile(bad_path, "Permissions = [ { User = \"bob\", Level = \"Read\", Pattern = \"Relative/...\" } ]\n");
	CHECK(RunDaemon({"permissions", "-Root", root_path.CStr(), "-File", bad_path.CStr()}).ExitCode == 1);
	CHECK(RunDaemon({"permissions", "-Root", root_path.CStr()}).Output == replaced.Output);

	// Bob connects to the already-running server and sees the updated permissions immediately.
	SessionTestClient bob;
	REQUIRE(bob.ConnectAndLogin(server.Port(), bob_token->View()).has_value());
	REQUIRE(bob.CreateWorkspace("bob-ws").has_value());
	REQUIRE(bob.UseWorkspace("bob-ws").has_value());

	// ListFiles hides Secret/Key.pem and shows only Public/Notes.txt.
	ListFilesRequest list_req;
	list_req.Stream = "//Game/Main";
	Result<Array<ListFilesResponse>, RemoteError> listed = bob.CallStream<ListFilesResponse>(list_req);
	REQUIRE(listed.has_value());
	size_t file_count = 0;

	for (const ListFilesResponse& frame : *listed)
	{
		for (const FileRecord& file : frame.Files)
		{
			CHECK(file.StreamPath == "Public/Notes.txt");
			++file_count;
		}
	}

	CHECK(file_count == 1);

	// FileLog on Secret/Key.pem is refused with PermissionDenied.
	FileLogRequest log_req;
	log_req.Stream = "//Game/Main";
	log_req.StreamPath = "Secret/Key.pem";
	Result<Array<FileLogResponse>, RemoteError> sec_log = bob.CallStream<FileLogResponse>(log_req);
	REQUIRE_FALSE(sec_log.has_value());
	CHECK(sec_log.error().Code() == EErrorCode::PermissionDenied);

	// ListChanges hides change 2 (which only touched Secret/Key.pem).
	ListChangesRequest changes_req;
	changes_req.Stream = "//Game/Main";
	Result<Array<ListChangesResponse>, RemoteError> changes = bob.CallStream<ListChangesResponse>(changes_req);
	REQUIRE(changes.has_value());
	size_t visible_changes = 0;

	for (const ListChangesResponse& frame : *changes)
	{
		for (const ChangeRecord& change : frame.Changes)
		{
			CHECK(change.Change == ChangeId{1});
			++visible_changes;
		}
	}

	CHECK(visible_changes == 1);

	// DescribeChange on change 2 is refused with PermissionDenied.
	DescribeChangeRequest desc_req;
	desc_req.Change = ChangeId{2};
	Result<Array<DescribeChangeResponse>, RemoteError> sec_desc = bob.CallStream<DescribeChangeResponse>(desc_req);
	REQUIRE_FALSE(sec_desc.has_value());
	CHECK(sec_desc.error().Code() == EErrorCode::PermissionDenied);

	// Opening Public/Notes.txt for Edit is refused because bob only has Read.
	OpenFilesRequest open_req;
	open_req.Action = EFileAction::Edit;
	OpenFileEntry& entry = open_req.Files.EmplaceBack();
	entry.StreamPath = "Public/Notes.txt";
	entry.BaseChange = ChangeId{1};
	Result<OpenFilesResponse, RemoteError> open_res = bob.Call<OpenFilesResponse>(open_req);
	REQUIRE_FALSE(open_res.has_value());
	CHECK(open_res.error().Code() == EErrorCode::PermissionDenied);

	// Grant bob Write on //Game/Main/Public/... while the server is running -> open now succeeds.
	WriteTextFile(
		perm_path,
		"Permissions = [\n"
		"\t{ User = \"admin\", Level = \"Admin\", Pattern = \"//...\" }\n"
		"\t{ User = \"bob\", Level = \"Write\", Pattern = \"//Game/Main/Public/...\" }\n"
		"]\n");
	REQUIRE(RunDaemon({"permissions", "-Root", root_path.CStr(), "-File", perm_path.CStr()}).ExitCode == 0);
	CHECK(bob.Call<OpenFilesResponse>(open_req).has_value());
}

TEST_CASE("crumbd backup, verify, obliterate, gc and report work end to end")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	const String root_path = server.Root.Path();

	SessionTestClient admin;
	REQUIRE(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(admin.CreateWorkspace("ws1").has_value());
	REQUIRE(admin.UseWorkspace("ws1").has_value());

	const SessionTestContent keep_content = MakeSessionContent(SessionTextBytes("keep me"));
	const SessionTestContent drop_content = MakeSessionContent(SessionTextBytes("drop secret key"));
	Array<String> p1;
	p1.PushBack("Keep.txt");
	const SessionTestContent* c1[] = {&keep_content};
	REQUIRE(admin.SubmitFiles(p1, c1, "add keep").has_value());

	Array<String> p2;
	p2.PushBack("Secret/Key.pem");
	const SessionTestContent* c2[] = {&drop_content};
	REQUIRE(admin.SubmitFiles(p2, c2, "add secret").has_value());

	// Backup while server is running, then verify the backup copy.
	TempPath backup_parent("DaemonBackup", true);
	const String backup_path = backup_parent.Sub("Copy");

	const CommandRun backup_run = RunDaemon({"backup", "-Root", root_path.CStr(), "-To", backup_path.CStr()});
	REQUIRE(backup_run.ExitCode == 0);
	CHECK(backup_run.Output.Contains("Backed up"));

	const CommandRun verify_backup = RunDaemon({"verify", "-Root", backup_path.CStr(), "-Json"});
	REQUIRE(verify_backup.ExitCode == 0);
	Result<JSONValue> verify_json = ParseJSON(verify_backup.Output.View().Trimmed());
	REQUIRE(verify_json.has_value());
	CHECK((*verify_json)["state"].AsString() == "ok");
	CHECK((*verify_json)["chunks_verified"].ToUInt64() == 2);

	// Report prints stream and type sizes in both text and JSON.
	const CommandRun report_text = RunDaemon({"report", "-Root", root_path.CStr()});
	REQUIRE(report_text.ExitCode == 0);
	CHECK(report_text.Output.Contains("//Game/Main"));
	CHECK(report_text.Output.Contains("Sizes by type:"));

	const CommandRun report_json_run = RunDaemon({"report", "-Root", root_path.CStr(), "-Json"});
	REQUIRE(report_json_run.ExitCode == 0);
	Result<JSONValue> report_json = ParseJSON(report_json_run.Output.View().Trimmed());
	REQUIRE(report_json.has_value());
	CHECK((*report_json)["streams"].ToUInt64() == 1);
	CHECK((*report_json)["total_contents"].ToUInt64() == 2);

	// Obliterate -Preview does not remove Secret/Key.pem.
	const CommandRun oblit_preview = RunDaemon({"obliterate", "Secret/Key.pem", "-Root", root_path.CStr(), "-Preview"});
	REQUIRE(oblit_preview.ExitCode == 0);
	CHECK(oblit_preview.Output.Contains("preview //Game/Main/Secret/Key.pem"));

	// Obliterate without -Yes cancels when confirmation is not 'yes'.
	const CommandRun oblit_no = RunDaemonWithInput({"obliterate", "Secret/Key.pem", "-Root", root_path.CStr()}, "no\n");
	CHECK(oblit_no.ExitCode == 1);

	// Obliterate proceeds when user types 'yes'.
	const CommandRun oblit_yes = RunDaemonWithInput({"obliterate", "Secret/Key.pem", "-Root", root_path.CStr()}, "yes\n");
	REQUIRE(oblit_yes.ExitCode == 0);
	CHECK(oblit_yes.Output.Contains("obliterated //Game/Main/Secret/Key.pem"));

	// GC preview reports 1 chunk to remove, real GC removes it, and verify passes cleanly.
	const CommandRun gc_preview = RunDaemon({"gc", "-Root", root_path.CStr(), "-Preview", "-Json"});
	REQUIRE(gc_preview.ExitCode == 0);
	Result<JSONValue> gc_preview_json = ParseJSON(gc_preview.Output.View().Trimmed());
	REQUIRE(gc_preview_json.has_value());
	CHECK((*gc_preview_json)["preview"].AsBool());
	CHECK((*gc_preview_json)["removed_chunks"].ToUInt64() == 1);

	const CommandRun gc_run = RunDaemon({"gc", "-Root", root_path.CStr(), "-Json"});
	REQUIRE(gc_run.ExitCode == 0);
	Result<JSONValue> gc_json = ParseJSON(gc_run.Output.View().Trimmed());
	REQUIRE(gc_json.has_value());
	CHECK_FALSE((*gc_json)["preview"].AsBool());
	CHECK((*gc_json)["removed_chunks"].ToUInt64() == 1);
	CHECK((*gc_json)["live_chunks"].ToUInt64() == 1);

	const CommandRun verify_after = RunDaemon({"verify", "-Root", root_path.CStr()});
	REQUIRE(verify_after.ExitCode == 0);
	CHECK(verify_after.Output.Contains("0 issue(s)"));
}
