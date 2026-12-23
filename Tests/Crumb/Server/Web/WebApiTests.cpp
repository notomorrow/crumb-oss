// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Json/JSON.hpp>
#include <Core/Net/NetSocketTCP.hpp>
#include <Core/TextParsing.hpp>
#include <Crumb/Server/Session/Server.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>
#include <Shared/TempPath.hpp>

using namespace CR;

namespace {

struct HttpTestResponse
{
	uint16 Status = 0;
	String Headers;
	String Body;
};

HttpTestResponse SendHttp(
	uint16 port,
	StringView method,
	StringView target,
	StringView extra_headers = {},
	StringView body = {})
{
	NetSocketTCP socket;
	REQUIRE(socket.Connect(NetAddress(htonl(INADDR_LOOPBACK), port)).has_value());
	(void)socket.SetReceiveTimeout(5000);
	(void)socket.SetSendTimeout(5000);

	String request = Format("{} {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nConnection: close\r\n", method, target, port);

	if (!extra_headers.IsEmpty())
	{
		request.Append(extra_headers);
	}

	if (!body.IsEmpty())
	{
		request.Append(Format("Content-Length: {}\r\n", body.Size()));
	}

	request.Append("\r\n");
	request.Append(body);

	REQUIRE(socket.SendAll(ConstByteView(reinterpret_cast<const std::byte*>(request.Data()), request.Size())).has_value());

	String raw;
	std::byte buffer[4096];

	while (true)
	{
		Result<size_t> count = socket.Receive(ByteView(buffer, sizeof(buffer)));

		if (!count.has_value() || *count == 0)
		{
			break;
		}

		raw.Append(StringView(reinterpret_cast<const char*>(buffer), *count));
	}

	HttpTestResponse response;
	const size_t sep = raw.View().Find("\r\n\r\n");
	REQUIRE(sep != kInvalidIndex);
	response.Headers = String(raw.View().Substring(0, sep));
	response.Body = String(raw.View().Substring(sep + 4));

	const size_t sp1 = response.Headers.View().Find(' ');
	REQUIRE(sp1 != kInvalidIndex);
	const size_t sp2 = response.Headers.View().Find(' ', sp1 + 1);
	REQUIRE(sp2 != kInvalidIndex);
	const StringView code_text = response.Headers.View().Substring(sp1 + 1, sp2 - sp1 - 1);
	REQUIRE(ParseNumberText(code_text, response.Status));

	return response;
}

String ExtractCookieValue(StringView headers, StringView name)
{
	const String needle = Format("{}=", name);
	const size_t start = headers.Find(needle.View());

	if (start == kInvalidIndex)
	{
		return {};
	}

	const size_t value_start = start + needle.Size();
	const size_t semi = headers.Find(';', value_start);
	const size_t cr = headers.Find('\r', value_start);
	const size_t end = std::min(semi, cr);

	return String(end == kInvalidIndex ? headers.Substring(value_start) : headers.Substring(value_start, end - value_start));
}

} // namespace

TEST_CASE("Web API enforces token auth, serves read-only history/files/diffs, and rejects writes")
{
	TempPath root("WebApi", true);
	TempPath web_dir("WebStatic", true);
	REQUIRE(WriteTextFileAtomically(JoinPath(web_dir.Path(), "index.html"), "<!doctype html><title>crumb</title>").has_value());

	Result<ServerRootInfo> info = InitServerRoot(root.Path(), "admin");
	REQUIRE(info.has_value());

	ServerSettings settings;
	settings.Root = root.Path();
	settings.Port = 0;
	settings.WebPort = 0;
	settings.WebDir = web_dir.Path();
	settings.bWebLoopbackOnly = true;
	settings.bWebRequireAuth = true;

	Server server;
	REQUIRE(server.Start(settings).has_value());
	REQUIRE(server.GetWebPort() != 0);

	{
		Depot depot;
		REQUIRE(depot.Open(root.Path()).has_value());
		REQUIRE(depot.CreateDepot("Game").has_value());
		depot.Close();
	}

	SessionTestClient client;
	REQUIRE(client.ConnectAndLogin(server.GetPort(), info->AdminToken.View()).has_value());
	REQUIRE(client.CreateWorkspace("ws", "//Game/Main").has_value());
	REQUIRE(client.UseWorkspace("ws").has_value());

	const SessionTestContent v1 = MakeSessionContent(SessionTextBytes("alpha\nhello\nomega\n"));
	const Array<String> paths{String("Source/Hello.txt")};
	const Array<const SessionTestContent*> v1_contents{&v1};
	const Result<CommitSubmitResponse, RemoteError> first =
		client.SubmitFiles(Span<const String>(paths.Data(), paths.Size()), v1_contents, "Initial file");
	REQUIRE(first.has_value());
	REQUIRE(first->Change == ChangeId(1));

	OpenFilesRequest edit_req;
	edit_req.Action = EFileAction::Edit;
	edit_req.Files.EmplaceBack();
	edit_req.Files[0].StreamPath = "Source/Hello.txt";
	edit_req.Files[0].BaseChange = ChangeId(1);
	const Result<OpenFilesResponse, RemoteError> opened = client.Call<OpenFilesResponse>(edit_req);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Files.Size() == 1);

	const SessionTestContent v2 = MakeSessionContent(SessionTextBytes("alpha\nhello world\nomega\n"));
	SubmitPlan edit_plan;
	edit_plan.SubmitKey = UUID();
	edit_plan.Description = "Update greeting";
	edit_plan.Files.PushBack(MakeSessionSubmitFile(opened->Files[0], &v2));
	const Array<const SessionTestContent*> v2_contents{&v2};
	const Result<CommitSubmitResponse, RemoteError> second = client.BeginAndCommit(edit_plan, v2_contents);
	REQUIRE(second.has_value());
	REQUIRE(second->Change == ChangeId(2));

	OpenFilesRequest leave_open;
	leave_open.Action = EFileAction::Edit;
	leave_open.Files.EmplaceBack();
	leave_open.Files[0].StreamPath = "Source/Hello.txt";
	leave_open.Files[0].BaseChange = ChangeId(2);
	REQUIRE(client.Call<OpenFilesResponse>(leave_open).has_value());

	const uint16 web_port = server.GetWebPort();

	// Static files work and path traversal is refused.
	const HttpTestResponse index = SendHttp(web_port, "GET", "/");
	CHECK(index.Status == 200);
	CHECK(index.Body.View().Find("<title>crumb</title>") != kInvalidIndex);
	CHECK(SendHttp(web_port, "GET", "/../secret.txt").Status == 404);
	CHECK(SendHttp(web_port, "GET", "/%2e%2e/secret.txt").Status == 404);

	// Unauthenticated API calls are refused.
	CHECK(SendHttp(web_port, "GET", "/api/info").Status == 401);
	CHECK(SendHttp(web_port, "GET", "/api/changes").Status == 401);
	CHECK(SendHttp(web_port, "GET", "/api/files").Status == 401);
	CHECK(SendHttp(web_port, "GET", "/api/file/content?path=Source/Hello.txt").Status == 401);
	CHECK(SendHttp(web_port, "GET", "/api/opened").Status == 401);

	// Non-GET/HEAD endpoints are refused as read-only.
	CHECK(SendHttp(web_port, "POST", "/api/changes").Status == 405);

	// Invalid token fails sign-in.
	const HttpTestResponse bad_login = SendHttp(
		web_port,
		"POST",
		"/api/session",
		"Content-Type: application/json\r\n",
		"{\"token\":\"not-a-real-token\"}");
	CHECK(bad_login.Status == 401);

	// Valid token signs in and sets HttpOnly cookie (with Secure behind HTTPS proxy).
	const String login_body = Format("{{\"token\":\"{}\"}}", info->AdminToken.View());
	const HttpTestResponse good_login = SendHttp(
		web_port,
		"POST",
		"/api/session",
		"Content-Type: application/json\r\nX-Forwarded-Proto: https\r\n",
		login_body.View());
	REQUIRE(good_login.Status == 200);
	CHECK(good_login.Headers.View().Find("HttpOnly") != kInvalidIndex);
	CHECK(good_login.Headers.View().Find("Secure") != kInvalidIndex);
	const String cookie_token = ExtractCookieValue(good_login.Headers.View(), "crumb_token");
	REQUIRE(!cookie_token.IsEmpty());
	const String cookie_header = Format("Cookie: crumb_token={}\r\n", cookie_token.View());

	// /api/info with cookie.
	const HttpTestResponse api_info = SendHttp(web_port, "GET", "/api/info", cookie_header.View());
	REQUIRE(api_info.Status == 200);
	Result<JSONValue> info_json = ParseJSON(api_info.Body.View());
	REQUIRE(info_json.has_value());
	CHECK((*info_json)["latestChange"].ToUInt64() == 2);
	CHECK((*info_json)["user"].AsString() == "admin");

	// /api/depots with Bearer header.
	const String bearer = Format("Authorization: Bearer {}\r\n", info->AdminToken.View());
	const HttpTestResponse depots = SendHttp(web_port, "GET", "/api/depots", bearer.View());
	REQUIRE(depots.Status == 200);
	CHECK(depots.Body.View().Find("//Game/Main") != kInvalidIndex);

	// /api/changes and /api/changes/2/diff.
	const HttpTestResponse changes = SendHttp(web_port, "GET", "/api/changes?stream=//Game/Main", cookie_header.View());
	REQUIRE(changes.Status == 200);
	CHECK(changes.Body.View().Find("Update greeting") != kInvalidIndex);

	const HttpTestResponse diff = SendHttp(web_port, "GET", "/api/changes/2/diff?path=Source/Hello.txt", cookie_header.View());
	REQUIRE(diff.Status == 200);
	CHECK(diff.Body.View().Find("-hello\\n") != kInvalidIndex);
	CHECK(diff.Body.View().Find("+hello world\\n") != kInvalidIndex);

	// /api/files directory listing.
	const HttpTestResponse root_files = SendHttp(web_port, "GET", "/api/files?stream=//Game/Main", cookie_header.View());
	REQUIRE(root_files.Status == 200);
	CHECK(root_files.Body.View().Find("\"Source\"") != kInvalidIndex);

	const HttpTestResponse src_files = SendHttp(web_port, "GET", "/api/files?stream=//Game/Main&dir=Source", cookie_header.View());
	REQUIRE(src_files.Status == 200);
	CHECK(src_files.Body.View().Find("Source/Hello.txt") != kInvalidIndex);

	// /api/file/log and /api/file/content at head and @1.
	const HttpTestResponse file_log = SendHttp(web_port, "GET", "/api/file/log?stream=//Game/Main&path=Source/Hello.txt", cookie_header.View());
	REQUIRE(file_log.Status == 200);
	Result<JSONValue> log_json = ParseJSON(file_log.Body.View());
	REQUIRE(log_json.has_value());
	CHECK((*log_json)["revisions"].AsArray().Size() == 2);

	const HttpTestResponse content_head = SendHttp(web_port, "GET", "/api/file/content?stream=//Game/Main&path=Source/Hello.txt", cookie_header.View());
	REQUIRE(content_head.Status == 200);
	CHECK(content_head.Body == "alpha\nhello world\nomega\n");

	const HttpTestResponse content_v1 = SendHttp(web_port, "GET", "/api/file/content?stream=//Game/Main&path=Source/Hello.txt&change=1", cookie_header.View());
	REQUIRE(content_v1.Status == 200);
	CHECK(content_v1.Body == "alpha\nhello\nomega\n");

	// /api/opened lists the file we left open.
	const HttpTestResponse opened_res = SendHttp(web_port, "GET", "/api/opened?stream=//Game/Main", cookie_header.View());
	REQUIRE(opened_res.Status == 200);
	CHECK(opened_res.Body.View().Find("Source/Hello.txt") != kInvalidIndex);
	CHECK(opened_res.Body.View().Find("\"ws\"") != kInvalidIndex);

	// Sign out clears the cookie.
	const HttpTestResponse logout = SendHttp(web_port, "DELETE", "/api/session", cookie_header.View());
	CHECK(logout.Status == 200);
	CHECK(logout.Headers.View().Find("Max-Age=0") != kInvalidIndex);

	server.Stop();
}
