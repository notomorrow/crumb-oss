// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Web/WebApi.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Json/JSON.hpp>
#include <Core/TextParsing.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Depot/RevisionSpec.hpp>
#include <Crumb/Common/Text/DiffText.hpp>
#include <Crumb/Common/Text/UnifiedDiff.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/ServerVersion.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

#include <algorithm>
#include <utility>

namespace CR {

namespace {

constexpr StringView kAuthCookieName = "crumb_token";
constexpr uint32 kDefaultMaxChanges = 50;
constexpr uint32 kMaxAllowedChanges = 200;
constexpr uint32 kDefaultMaxFileLog = 50;
constexpr uint32 kMaxAllowedFileLog = 200;
constexpr size_t kDefaultDiffContext = 3;
constexpr size_t kMaxDiffContext = 50;
constexpr uint64 kMaxDiffFileBytes = 1024 * 1024;
constexpr uint64 kMaxTotalChangeDiffBytes = 4 * 1024 * 1024;
constexpr uint64 kMaxRawStreamBytes = 128 * 1024 * 1024;
constexpr size_t kMaxDirectoryFilterLen = 256;

void SendJSON(
	HttpResponseWriter& response,
	uint16 status,
	StringView reason,
	const JSONValue& value,
	const Array<HttpPair>& extra_headers = {})
{
	const String text = WriteJSON(value, false);
	Array<HttpPair> headers = extra_headers;
	headers.PushBack(HttpPair{String("Cache-Control"), String("no-store")});
	(void)response.Send(
		status,
		reason,
		"application/json; charset=utf-8",
		ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size()),
		headers);
}

void SendJSONError(HttpResponseWriter& response, uint16 status, StringView reason, StringView message)
{
	JSONObject error;
	error.Set("error", String(message));
	SendJSON(response, status, reason, JSONValue(std::move(error)));
}

void SendDepotError(HttpResponseWriter& response, const DepotError& error)
{
	uint16 status = 500;
	StringView reason = "Internal Server Error";

	switch (error.Code())
	{
	case EErrorCode::InvalidArgument:
		status = 400;
		reason = "Bad Request";
		break;
	case EErrorCode::Unauthenticated:
		status = 401;
		reason = "Unauthorized";
		break;
	case EErrorCode::PermissionDenied:
		status = 403;
		reason = "Forbidden";
		break;
	case EErrorCode::NotFound:
		status = 404;
		reason = "Not Found";
		break;
	default:
		break;
	}

	SendJSONError(response, status, reason, error.Message());
}

StringView ActionName(EFileAction action)
{
	switch (action)
	{
	case EFileAction::Add:
		return "Add";
	case EFileAction::Edit:
		return "Edit";
	case EFileAction::Delete:
		return "Delete";
	case EFileAction::MoveAdd:
		return "MoveAdd";
	case EFileAction::MoveDelete:
		return "MoveDelete";
	case EFileAction::Branch:
		return "Branch";
	case EFileAction::Integrate:
		return "Integrate";
	}

	return "Unknown";
}

String ContentIdText(const ContentHash& hash)
{
	if (hash == ContentHash{})
	{
		return {};
	}

	char buffer[ContentHash::kTextLength];
	hash.WriteText(buffer);

	return String(StringView(buffer, sizeof(buffer)));
}

bool ParseUInt64Param(StringView text, uint64& out_value)
{
	const StringView trimmed = text.Trimmed();

	if (trimmed.IsEmpty())
	{
		return false;
	}

	return ParseNumberText(trimmed, out_value);
}

bool IsSafeCookieToken(StringView token)
{
	if (token.IsEmpty() || token.Size() > 512)
	{
		return false;
	}

	for (const char ch : token)
	{
		const unsigned char byte = static_cast<unsigned char>(ch);

		if (byte <= 0x20 || byte >= 0x7f || ch == ';' || ch == ',' || ch == '"' || ch == '\\')
		{
			return false;
		}
	}

	return true;
}

bool IsSecureRequest(const HttpRequest& request)
{
	const StringView proto = request.FindHeader("X-Forwarded-Proto");

	return EqualsIgnoreAsciiCase(proto.Trimmed(), "https");
}

String ExtractToken(const HttpRequest& request)
{
	const StringView auth = request.FindHeader("Authorization");

	if (!auth.IsEmpty())
	{
		constexpr StringView kBearer = "Bearer ";

		if (auth.Size() > kBearer.Size() && EqualsIgnoreAsciiCase(auth.Substring(0, kBearer.Size()), kBearer))
		{
			return String(auth.Substring(kBearer.Size()).Trimmed());
		}
	}

	const StringView cookie = request.FindCookie(kAuthCookieName);

	if (!cookie.IsEmpty())
	{
		return String(cookie);
	}

	return {};
}

bool CheckOriginSameHost(const HttpRequest& request)
{
	const StringView origin = request.FindHeader("Origin");

	if (origin.IsEmpty())
	{
		return true;
	}

	const StringView host = request.FindHeader("Host");

	if (host.IsEmpty())
	{
		return false;
	}

	const size_t scheme_end = origin.Find("://");

	if (scheme_end == kInvalidIndex)
	{
		return false;
	}

	const StringView after_scheme = origin.Substring(scheme_end + 3);
	const size_t slash = after_scheme.Find('/');
	const StringView origin_host = slash == kInvalidIndex ? after_scheme : after_scheme.Substring(0, slash);

	return EqualsIgnoreAsciiCase(origin_host, host);
}

StringView ContentTypeForFile(StringView path, const FileType& type, bool& out_is_image, bool& out_is_svg)
{
	out_is_image = false;
	out_is_svg = false;

	const String lower = MakePathKey(path);
	const StringView view = lower.View();

	if (view.EndsWith(".png"))
	{
		out_is_image = true;

		return "image/png";
	}

	if (view.EndsWith(".jpg") || view.EndsWith(".jpeg"))
	{
		out_is_image = true;

		return "image/jpeg";
	}

	if (view.EndsWith(".gif"))
	{
		out_is_image = true;

		return "image/gif";
	}

	if (view.EndsWith(".webp"))
	{
		out_is_image = true;

		return "image/webp";
	}

	if (view.EndsWith(".bmp"))
	{
		out_is_image = true;

		return "image/bmp";
	}

	if (view.EndsWith(".ico"))
	{
		out_is_image = true;

		return "image/x-icon";
	}

	if (view.EndsWith(".svg"))
	{
		out_is_image = true;
		out_is_svg = true;

		return "image/svg+xml";
	}

	if (type.Base == EFileTypeBase::Text)
	{
		return "text/plain; charset=utf-8";
	}

	return "application/octet-stream";
}

Result<String> ReadContentAsText(Depot& depot, ChunkStore& store, const ContentHash& content_id, uint64 max_bytes)
{
	if (content_id == ContentHash{})
	{
		return String();
	}

	Array<ContentHash> ids;
	ids.PushBack(content_id);
	String text;
	Result<> failed;
	bool has_error = false;
	DepotResult<> listed = depot.ForEachChunkList(ids, [&](const ChunkedContent& content) -> Result<> {
		if (content.Size > max_bytes)
		{
			return CR_MAKE_ERROR("File is too large for inline diff ({} bytes)", content.Size);
		}

		text.Reserve(static_cast<size_t>(content.Size));

		for (const ContentChunk& chunk : content.Chunks)
		{
			CR_TRY_ASSIGN(Optional<ByteBuffer> decoded, store.GetDecoded(chunk.Hash));

			if (!decoded.HasValue())
			{
				return CR_MAKE_ERROR("Missing chunk in store");
			}

			text.Append(StringView(reinterpret_cast<const char*>(decoded->Data()), decoded->Size()));
		}

		return {};
	});

	if (!listed.has_value())
	{
		has_error = true;
		failed = Error(listed.error().Message());
	}

	if (has_error)
	{
		return failed.error();
	}

	return text;
}

JSONObject ChangeToJSON(const DepotChange& change)
{
	JSONObject object;
	object.Set("id", std::to_underlying(change.Id));
	object.Set("stream", change.StreamRoot);
	object.Set("user", change.UserName);
	object.Set("workspace", change.WorkspaceName);
	object.Set("time", change.Time);
	object.Set("description", change.Description);
	object.Set("numFiles", change.NumFiles);

	return object;
}

JSONObject RevisionToJSON(const DepotRevision& revision)
{
	JSONObject object;
	object.Set("fileId", std::to_underlying(revision.File));
	object.Set("path", revision.Path);
	object.Set("change", std::to_underlying(revision.Change));
	object.Set("revision", revision.Number);
	object.Set("action", ActionName(revision.Action));
	object.Set("type", revision.Type.ToString());
	object.Set("isText", revision.Type.Base == EFileTypeBase::Text);
	object.Set("isExclusive", revision.Type.HasFlag(EFileTypeFlags::Exclusive));
	object.Set("size", revision.Size);
	object.Set("contentId", ContentIdText(revision.Content));

	return object;
}

DepotResult<Optional<DepotRevision>> FindPreviousRevision(
	Depot& depot,
	StreamId stream,
	StringView path,
	ChangeId before_change)
{
	if (std::to_underlying(before_change) <= 1)
	{
		return Optional<DepotRevision>();
	}

	const ChangeId up_to = ChangeId(std::to_underlying(before_change) - 1);
	DepotResult<Array<DepotLogEntry>> entries = depot.GetFileLog(stream, path, 1, up_to);

	if (!entries.has_value())
	{
		if (entries.error().Code() == EErrorCode::NotFound)
		{
			return Optional<DepotRevision>();
		}

		return std::move(entries.error());
	}

	if (entries->IsEmpty() || IsRemovingAction((*entries)[0].Revision.Action))
	{
		return Optional<DepotRevision>();
	}

	return Optional<DepotRevision>((*entries)[0].Revision);
}

JSONObject BuildFileDiff(
	Depot& depot,
	ChunkStore& store,
	const DepotStream& stream,
	const DepotRevision& target,
	const Optional<DepotRevision>& base,
	size_t context_lines)
{
	JSONObject result;
	result.Set("path", target.Path);
	result.Set("action", ActionName(target.Action));
	result.Set("type", target.Type.ToString());
	result.Set("toChange", std::to_underlying(target.Change));
	result.Set("toSize", target.Size);
	result.Set("toContentId", ContentIdText(target.Content));

	if (base.HasValue())
	{
		result.Set("fromChange", std::to_underlying(base->Change));
		result.Set("fromSize", base->Size);
		result.Set("fromContentId", ContentIdText(base->Content));
	}
	else
	{
		result.Set("fromChange", JSONNull{});
		result.Set("fromSize", uint64(0));
		result.Set("fromContentId", String());
	}

	const bool target_is_text = IsRemovingAction(target.Action) || target.Type.Base == EFileTypeBase::Text;
	const bool base_is_text = !base.HasValue() || base->Type.Base == EFileTypeBase::Text;

	if (!target_is_text || !base_is_text)
	{
		result.Set("binary", true);
		result.Set("diff", String());

		return result;
	}

	result.Set("binary", false);

	const uint64 target_size = IsRemovingAction(target.Action) ? 0 : target.Size;
	const uint64 base_size = base.HasValue() ? base->Size : 0;

	if (target_size > kMaxDiffFileBytes || base_size > kMaxDiffFileBytes)
	{
		result.Set("tooLarge", true);
		result.Set("diff", String());

		return result;
	}

	String base_text;

	if (base.HasValue())
	{
		Result<String> read_base = ReadContentAsText(depot, store, base->Content, kMaxDiffFileBytes);

		if (!read_base.has_value())
		{
			result.Set("error", read_base.error().Message());
			result.Set("diff", String());

			return result;
		}

		base_text = std::move(*read_base);
	}

	String target_text;

	if (!IsRemovingAction(target.Action))
	{
		Result<String> read_target = ReadContentAsText(depot, store, target.Content, kMaxDiffFileBytes);

		if (!read_target.has_value())
		{
			result.Set("error", read_target.error().Message());
			result.Set("diff", String());

			return result;
		}

		target_text = std::move(*read_target);
	}

	const String base_label = base.HasValue()
	                              ? Format("{}/{}@{}", stream.Root.View(), base->Path.View(), base->Change)
	                              : String("/dev/null");
	const String other_label = IsRemovingAction(target.Action)
	                               ? String("/dev/null")
	                               : Format("{}/{}@{}", stream.Root.View(), target.Path.View(), target.Change);

	UnifiedDiffSettings settings;
	settings.BaseLabel = base_label.View();
	settings.OtherLabel = other_label.View();
	settings.ContextLines = context_lines;

	const Array<DiffEdit> edits = DiffText(base_text.View(), target_text.View());
	result.Set("diff", FormatUnifiedDiff(base_text.View(), target_text.View(), Span<const DiffEdit>(edits.Data(), edits.Size()), settings));

	return result;
}

bool ValidateOptionalStream(Depot& depot, StringView stream_name, DepotStream& out_stream, HttpResponseWriter& response)
{
	if (!stream_name.IsEmpty())
	{
		DepotResult<DepotStream> found = depot.FindStream(stream_name);

		if (!found.has_value())
		{
			SendDepotError(response, found.error());

			return false;
		}

		out_stream = std::move(*found);

		return true;
	}

	DepotResult<Array<DepotStream>> streams = depot.ListStreams();

	if (!streams.has_value())
	{
		SendDepotError(response, streams.error());

		return false;
	}

	if (streams->IsEmpty())
	{
		SendJSONError(response, 404, "Not Found", "No streams exist on this server");

		return false;
	}

	out_stream = std::move((*streams)[0]);

	return true;
}

size_t ParseContextLines(const HttpRequest& request)
{
	uint64 value = kDefaultDiffContext;

	if (ParseUInt64Param(request.FindQuery("context"), value))
	{
		return static_cast<size_t>(std::min<uint64>(value, kMaxDiffContext));
	}

	return kDefaultDiffContext;
}

String NormalizeDirPrefix(StringView raw)
{
	StringView trimmed = TrimSlashes(raw.Trimmed());

	if (trimmed.IsEmpty())
	{
		return {};
	}

	String out = NormalizeSlashes(trimmed);

	if (!out.View().EndsWith("/"))
	{
		out.PushBack('/');
	}

	return out;
}

} // namespace

WebApi::WebApi(Depot& depot, ChunkStore& store, const WebApiSettings& settings)
	: mDepot(depot), mStore(store), mSettings(settings)
{
}

bool WebApi::Handle(const HttpRequest& request, HttpResponseWriter& response) const
{
	const StringView path = request.Path.View();

	if (!path.StartsWith("/api/"))
	{
		return false;
	}

	const bool is_read_method = request.Method.View() == "GET" || request.Method.View() == "HEAD";

	if (path == "/api/session")
	{
		if (is_read_method)
		{
			JSONObject body;
			body.Set("authRequired", mSettings.bRequireAuth);

			if (!mSettings.bRequireAuth)
			{
				body.Set("authenticated", true);
				body.Set("user", String());
				SendJSON(response, 200, "OK", JSONValue(std::move(body)));

				return true;
			}

			const String token = ExtractToken(request);

			if (token.IsEmpty())
			{
				body.Set("authenticated", false);
				body.Set("user", String());
				SendJSON(response, 200, "OK", JSONValue(std::move(body)));

				return true;
			}

			DepotResult<UserId> user_id = mDepot.ValidateToken(token.View());

			if (!user_id.has_value())
			{
				body.Set("authenticated", false);
				body.Set("user", String());
				SendJSON(response, 200, "OK", JSONValue(std::move(body)));

				return true;
			}

			DepotResult<DepotUser> user = mDepot.GetUser(*user_id);
			body.Set("authenticated", true);
			body.Set("user", user.has_value() ? user->Name : String());
			SendJSON(response, 200, "OK", JSONValue(std::move(body)));

			return true;
		}

		if (request.Method.View() == "POST")
		{
			if (!CheckOriginSameHost(request))
			{
				SendJSONError(response, 403, "Forbidden", "Cross-origin request rejected");

				return true;
			}

			Result<JSONValue> parsed = ParseJSON(request.Body.View());

			if (!parsed.has_value() || !parsed->IsObject())
			{
				SendJSONError(response, 400, "Bad Request", "Expected JSON object with token");

				return true;
			}

			const JSONValue& token_value = (*parsed)["token"];

			if (!token_value.IsString())
			{
				SendJSONError(response, 400, "Bad Request", "Token must be a string");

				return true;
			}

			const StringView token = token_value.AsString().Trimmed();

			if (!IsSafeCookieToken(token))
			{
				SendJSONError(response, 400, "Bad Request", "Invalid token format");

				return true;
			}

			DepotResult<UserId> user_id = mDepot.ValidateToken(token);

			if (!user_id.has_value())
			{
				SendJSONError(response, 401, "Unauthorized", "Invalid or expired token");

				return true;
			}

			DepotResult<DepotUser> user = mDepot.GetUser(*user_id);
			String cookie = Format("{0}={1}; Path=/; HttpOnly; SameSite=Lax", kAuthCookieName, token);

			if (IsSecureRequest(request))
			{
				cookie.Append("; Secure");
			}

			Array<HttpPair> headers;
			headers.PushBack(HttpPair{String("Set-Cookie"), std::move(cookie)});

			JSONObject body;
			body.Set("authenticated", true);
			body.Set("user", user.has_value() ? user->Name : String());
			SendJSON(response, 200, "OK", JSONValue(std::move(body)), headers);

			return true;
		}

		if (request.Method.View() == "DELETE")
		{
			if (!CheckOriginSameHost(request))
			{
				SendJSONError(response, 403, "Forbidden", "Cross-origin request rejected");

				return true;
			}

			String cookie = Format("{}=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0", kAuthCookieName);

			if (IsSecureRequest(request))
			{
				cookie.Append("; Secure");
			}

			Array<HttpPair> headers;
			headers.PushBack(HttpPair{String("Set-Cookie"), std::move(cookie)});

			JSONObject body;
			body.Set("authenticated", false);
			SendJSON(response, 200, "OK", JSONValue(std::move(body)), headers);

			return true;
		}

		SendJSONError(response, 405, "Method Not Allowed", "Method not allowed");

		return true;
	}

	if (!is_read_method)
	{
		SendJSONError(response, 405, "Method Not Allowed", "The Crumb web API is read-only");

		return true;
	}

	String authenticated_user;

	if (mSettings.bRequireAuth)
	{
		const String token = ExtractToken(request);

		if (token.IsEmpty())
		{
			SendJSONError(response, 401, "Unauthorized", "Authentication required");

			return true;
		}

		DepotResult<UserId> user_id = mDepot.ValidateToken(token.View());

		if (!user_id.has_value())
		{
			SendJSONError(response, 401, "Unauthorized", "Invalid or expired token");

			return true;
		}

		DepotResult<DepotUser> user = mDepot.GetUser(*user_id);

		if (user.has_value())
		{
			authenticated_user = user->Name;
		}
	}

	if (path == "/api/info")
	{
		DepotResult<ChangeId> latest = mDepot.GetLatestChange();

		if (!latest.has_value())
		{
			SendDepotError(response, latest.error());

			return true;
		}

		JSONObject body;
		body.Set("serverId", mDepot.GetServerId().ToString());
		body.Set("version", DescribeServer());
		body.Set("latestChange", std::to_underlying(*latest));
		body.Set("authRequired", mSettings.bRequireAuth);
		body.Set("user", authenticated_user);
		SendJSON(response, 200, "OK", JSONValue(std::move(body)));

		return true;
	}

	if (path == "/api/depots")
	{
		DepotResult<Array<DepotRecord>> depots = mDepot.ListDepots();

		if (!depots.has_value())
		{
			SendDepotError(response, depots.error());

			return true;
		}

		DepotResult<Array<DepotStream>> streams = mDepot.ListStreams();

		if (!streams.has_value())
		{
			SendDepotError(response, streams.error());

			return true;
		}

		JSONArray depot_list;

		for (const DepotRecord& depot : *depots)
		{
			JSONObject depot_obj;
			depot_obj.Set("id", std::to_underlying(depot.Id));
			depot_obj.Set("name", depot.Name);
			depot_obj.Set("mainStreamId", std::to_underlying(depot.MainStream));
			JSONArray stream_list;

			for (const DepotStream& stream : *streams)
			{
				if (stream.Depot != depot.Id)
				{
					continue;
				}

				JSONObject stream_obj;
				stream_obj.Set("id", std::to_underlying(stream.Id));
				stream_obj.Set("name", stream.Name);
				stream_obj.Set("root", stream.Root);
				stream_obj.Set("parentId", std::to_underlying(stream.Parent));
				stream_obj.Set("createdChange", std::to_underlying(stream.CreatedChange));
				stream_obj.Set("state", stream.State == EStreamState::Open ? "Open" : "Closed");
				stream_list.PushBack(JSONValue(std::move(stream_obj)));
			}

			depot_obj.Set("streams", JSONValue(std::move(stream_list)));
			depot_list.PushBack(JSONValue(std::move(depot_obj)));
		}

		JSONObject body;
		body.Set("depots", JSONValue(std::move(depot_list)));
		SendJSON(response, 200, "OK", JSONValue(std::move(body)));

		return true;
	}

	if (path == "/api/changes")
	{
		DepotStream stream;

		if (!ValidateOptionalStream(mDepot, request.FindQuery("stream"), stream, response))
		{
			return true;
		}

		uint64 max_changes = kDefaultMaxChanges;

		if (ParseUInt64Param(request.FindQuery("max"), max_changes))
		{
			max_changes = std::clamp<uint64>(max_changes, 1, kMaxAllowedChanges);
		}
		else
		{
			max_changes = kDefaultMaxChanges;
		}

		Optional<ChangeId> before;
		uint64 before_num = 0;

		if (ParseUInt64Param(request.FindQuery("before"), before_num) && before_num > 0)
		{
			before = ChangeId(before_num);
		}

		Array<PathPattern> patterns;
		const StringView path_filter = request.FindQuery("path").Trimmed();

		if (!path_filter.IsEmpty())
		{
			Result<PathPattern> parsed_pattern = PathPattern::Parse(path_filter);

			if (!parsed_pattern.has_value())
			{
				SendJSONError(response, 400, "Bad Request", parsed_pattern.error().Message());

				return true;
			}

			patterns.PushBack(std::move(*parsed_pattern));
		}

		DepotFileFilter filter;
		filter.Patterns = Span<const PathPattern>(patterns.Data(), patterns.Size());

		const uint32 query_count = static_cast<uint32>(max_changes + 1);
		DepotResult<Array<DepotChange>> changes = mDepot.GetChanges(stream.Id, filter, query_count, before);

		if (!changes.has_value())
		{
			SendDepotError(response, changes.error());

			return true;
		}

		const bool has_more = changes->Size() > max_changes;
		const size_t emit_count = has_more ? static_cast<size_t>(max_changes) : changes->Size();
		JSONArray list;

		for (size_t index = 0; index < emit_count; ++index)
		{
			list.PushBack(JSONValue(ChangeToJSON((*changes)[index])));
		}

		JSONObject body;
		body.Set("stream", stream.Root);
		body.Set("hasMore", has_more);

		if (has_more && emit_count > 0)
		{
			body.Set("nextBefore", std::to_underlying((*changes)[emit_count - 1].Id));
		}
		else
		{
			body.Set("nextBefore", JSONNull{});
		}

		body.Set("changes", JSONValue(std::move(list)));
		SendJSON(response, 200, "OK", JSONValue(std::move(body)));

		return true;
	}

	constexpr StringView kChangesPrefix = "/api/changes/";

	if (path.StartsWith(kChangesPrefix))
	{
		const StringView remainder = path.Substring(kChangesPrefix.Size());
		const size_t slash = remainder.Find('/');
		const StringView id_text = slash == kInvalidIndex ? remainder : remainder.Substring(0, slash);
		const StringView sub = slash == kInvalidIndex ? StringView() : remainder.Substring(slash + 1);

		uint64 change_num = 0;

		if (!ParseUInt64Param(id_text, change_num) || change_num == 0)
		{
			SendJSONError(response, 400, "Bad Request", "Invalid change number");

			return true;
		}

		const ChangeId change_id = ChangeId(change_num);

		if (sub.IsEmpty())
		{
			JSONArray files;
			DepotResult<DepotChange> described = mDepot.DescribeChange(change_id, [&](const DepotRevision& rev) -> Result<> {
				files.PushBack(JSONValue(RevisionToJSON(rev)));

				return {};
			});

			if (!described.has_value())
			{
				SendDepotError(response, described.error());

				return true;
			}

			JSONObject body = ChangeToJSON(*described);
			body.Set("numFiles", static_cast<uint64>(files.Size()));
			body.Set("files", JSONValue(std::move(files)));
			SendJSON(response, 200, "OK", JSONValue(std::move(body)));

			return true;
		}

		if (sub == "diff")
		{
			const StringView only_path = TrimSlashes(request.FindQuery("path").Trimmed());
			const String folded_only_path = only_path.IsEmpty() ? String() : FoldPathCase(only_path);
			const size_t context = ParseContextLines(request);
			Array<DepotRevision> revisions;
			DepotResult<DepotChange> described = mDepot.DescribeChange(change_id, [&](const DepotRevision& rev) -> Result<> {
				if (folded_only_path.IsEmpty() || FoldPathCase(rev.Path.View()).View() == folded_only_path.View())
				{
					revisions.PushBack(rev);
				}

				return {};
			});

			if (!described.has_value())
			{
				SendDepotError(response, described.error());

				return true;
			}

			if (!only_path.IsEmpty() && revisions.IsEmpty())
			{
				SendJSONError(response, 404, "Not Found", "File not found in this change");

				return true;
			}

			DepotResult<DepotStream> stream = mDepot.GetStream(described->Stream);

			if (!stream.has_value())
			{
				SendDepotError(response, stream.error());

				return true;
			}

			JSONArray diffs;
			uint64 total_bytes = 0;
			bool truncated = false;

			for (const DepotRevision& revision : revisions)
			{
				if (only_path.IsEmpty() && total_bytes >= kMaxTotalChangeDiffBytes)
				{
					truncated = true;
					break;
				}

				Optional<DepotRevision> previous;
				DepotResult<Optional<DepotRevision>> found_prev =
					FindPreviousRevision(mDepot, stream->Id, revision.Path.View(), revision.Change);

				if (found_prev.has_value())
				{
					previous = std::move(*found_prev);
				}

				JSONObject diff_obj = BuildFileDiff(mDepot, mStore, *stream, revision, previous, context);

				if (const JSONValue* diff_val = diff_obj.Find("diff"); diff_val != nullptr && diff_val->IsString())
				{
					total_bytes += diff_val->AsString().Size();
				}

				diffs.PushBack(JSONValue(std::move(diff_obj)));
			}

			JSONObject body;
			body.Set("change", std::to_underlying(change_id));
			body.Set("stream", stream->Root);
			body.Set("truncated", truncated);
			body.Set("files", JSONValue(std::move(diffs)));
			SendJSON(response, 200, "OK", JSONValue(std::move(body)));

			return true;
		}

		SendJSONError(response, 404, "Not Found", "Not found");

		return true;
	}

	if (path == "/api/files")
	{
		DepotStream stream;

		if (!ValidateOptionalStream(mDepot, request.FindQuery("stream"), stream, response))
		{
			return true;
		}

		Optional<ChangeId> at_change;
		uint64 change_num = 0;

		if (ParseUInt64Param(request.FindQuery("change"), change_num) && change_num > 0)
		{
			at_change = ChangeId(change_num);
		}

		const String dir_prefix = NormalizeDirPrefix(request.FindQuery("dir"));
		const String folded_dir = FoldPathCase(dir_prefix.View());
		const StringView raw_query = request.FindQuery("q").Trimmed();
		const String query_folded = raw_query.Size() <= kMaxDirectoryFilterLen ? FoldPathCase(raw_query) : String();

		struct FolderSummary
		{
			String Name;
			String FoldedName;
			String Path;
			uint64 FileCount = 0;
			ChangeId LatestChange = {};
		};

		Array<FolderSummary> folders;
		HashMap<String, size_t> folder_index;
		JSONArray files;

		Array<PathPattern> dir_patterns;

		if (!dir_prefix.IsEmpty())
		{
			if (Result<PathPattern> parsed = PathPattern::Parse(Format("{}...", dir_prefix.View()).View()); parsed.has_value())
			{
				dir_patterns.PushBack(std::move(*parsed));
			}
		}

		DepotFileFilter filter;
		filter.Patterns = Span<const PathPattern>(dir_patterns.Data(), dir_patterns.Size());
		DepotResult<ChangeId> listed_change = mDepot.ForEachFileAt(stream.Id, at_change, filter, [&](const DepotRevision& rev) -> Result<> {
			if (!folded_dir.IsEmpty())
			{
				if (rev.Path.Size() < dir_prefix.Size() ||
				    FoldPathCase(rev.Path.View().Substring(0, dir_prefix.Size())).View() != folded_dir.View())
				{
					return {};
				}
			}

			const StringView rest = rev.Path.View().Substring(dir_prefix.Size());

			if (!query_folded.IsEmpty())
			{
				const String folded_rest = FoldPathCase(rest);

				if (folded_rest.View().Find(query_folded.View()) == kInvalidIndex)
				{
					return {};
				}

				if (files.Size() < 500)
				{
					files.PushBack(JSONValue(RevisionToJSON(rev)));
				}

				return {};
			}

			const size_t slash = rest.Find('/');

			if (slash != kInvalidIndex)
			{
				const StringView folder_name = rest.Substring(0, slash);
				String folder_folded = FoldPathCase(folder_name);

				if (const auto found = folder_index.Find(folder_folded); found != folder_index.end())
				{
					FolderSummary& existing = folders[found->Value];
					++existing.FileCount;

					if (rev.Change > existing.LatestChange)
					{
						existing.LatestChange = rev.Change;
					}
				}
				else
				{
					const size_t slot = folders.Size();
					folder_index.Insert(folder_folded, slot);
					FolderSummary& added = folders.EmplaceBack();
					added.Name = String(folder_name);
					added.FoldedName = std::move(folder_folded);
					added.Path = Format("{}{}", dir_prefix.View(), folder_name);
					added.FileCount = 1;
					added.LatestChange = rev.Change;
				}

				return {};
			}

			files.PushBack(JSONValue(RevisionToJSON(rev)));

			return {};
		});

		if (!listed_change.has_value())
		{
			SendDepotError(response, listed_change.error());

			return true;
		}

		std::sort(folders.begin(), folders.end(), [](const FolderSummary& a, const FolderSummary& b) {
			return a.FoldedName.View() < b.FoldedName.View();
		});

		JSONArray folder_list;

		for (const FolderSummary& entry : folders)
		{
			JSONObject obj;
			obj.Set("name", entry.Name);
			obj.Set("path", entry.Path);
			obj.Set("fileCount", entry.FileCount);
			obj.Set("latestChange", std::to_underlying(entry.LatestChange));
			folder_list.PushBack(JSONValue(std::move(obj)));
		}

		JSONObject body;
		body.Set("stream", stream.Root);
		body.Set("dir", TrimSlashes(dir_prefix.View()));
		body.Set("change", std::to_underlying(*listed_change));
		body.Set("folders", JSONValue(std::move(folder_list)));
		body.Set("files", JSONValue(std::move(files)));
		SendJSON(response, 200, "OK", JSONValue(std::move(body)));

		return true;
	}

	if (path == "/api/file/log")
	{
		DepotStream stream;

		if (!ValidateOptionalStream(mDepot, request.FindQuery("stream"), stream, response))
		{
			return true;
		}

		const StringView file_path = TrimSlashes(request.FindQuery("path").Trimmed());

		if (file_path.IsEmpty() || !ValidateStreamPath(file_path).has_value())
		{
			SendJSONError(response, 400, "Bad Request", "Invalid or missing file path");

			return true;
		}

		uint64 max_revs = kDefaultMaxFileLog;

		if (ParseUInt64Param(request.FindQuery("max"), max_revs))
		{
			max_revs = std::clamp<uint64>(max_revs, 1, kMaxAllowedFileLog);
		}
		else
		{
			max_revs = kDefaultMaxFileLog;
		}

		Optional<ChangeId> up_to;
		uint64 up_to_num = 0;

		if (ParseUInt64Param(request.FindQuery("change"), up_to_num) && up_to_num > 0)
		{
			up_to = ChangeId(up_to_num);
		}

		DepotResult<Array<DepotLogEntry>> entries = mDepot.GetFileLog(stream.Id, file_path, static_cast<uint32>(max_revs), up_to);

		if (!entries.has_value())
		{
			SendDepotError(response, entries.error());

			return true;
		}

		JSONArray list;

		for (const DepotLogEntry& entry : *entries)
		{
			JSONObject obj = RevisionToJSON(entry.Revision);
			obj.Set("user", entry.Change.UserName);
			obj.Set("workspace", entry.Change.WorkspaceName);
			obj.Set("time", entry.Change.Time);
			obj.Set("description", entry.Change.Description);
			list.PushBack(JSONValue(std::move(obj)));
		}

		JSONObject body;
		body.Set("stream", stream.Root);
		body.Set("path", String(file_path));
		body.Set("revisions", JSONValue(std::move(list)));
		SendJSON(response, 200, "OK", JSONValue(std::move(body)));

		return true;
	}

	if (path == "/api/file/diff")
	{
		DepotStream stream;

		if (!ValidateOptionalStream(mDepot, request.FindQuery("stream"), stream, response))
		{
			return true;
		}

		const StringView file_path = TrimSlashes(request.FindQuery("path").Trimmed());

		if (file_path.IsEmpty() || !ValidateStreamPath(file_path).has_value())
		{
			SendJSONError(response, 400, "Bad Request", "Invalid or missing file path");

			return true;
		}

		const size_t context = ParseContextLines(request);
		RevisionSelector to_selector = RevisionHead{};
		uint64 to_num = 0;

		if (ParseUInt64Param(request.FindQuery("to"), to_num) && to_num > 0)
		{
			to_selector = RevisionAtChange{ChangeId(to_num)};
		}

		DepotResult<DepotRevision> target = mDepot.ResolveRevision(stream.Id, file_path, to_selector);

		if (!target.has_value())
		{
			SendDepotError(response, target.error());

			return true;
		}

		Optional<DepotRevision> base;
		uint64 from_num = 0;

		if (ParseUInt64Param(request.FindQuery("from"), from_num) && from_num > 0)
		{
			DepotResult<DepotRevision> found_base = mDepot.ResolveRevision(stream.Id, file_path, RevisionAtChange{ChangeId(from_num)});

			if (found_base.has_value())
			{
				base = std::move(*found_base);
			}
		}
		else
		{
			DepotResult<Optional<DepotRevision>> found_prev = FindPreviousRevision(mDepot, stream.Id, file_path, target->Change);

			if (found_prev.has_value())
			{
				base = std::move(*found_prev);
			}
		}

		JSONObject body = BuildFileDiff(mDepot, mStore, stream, *target, base, context);
		body.Set("stream", stream.Root);
		SendJSON(response, 200, "OK", JSONValue(std::move(body)));

		return true;
	}

	if (path == "/api/file/content")
	{
		DepotStream stream;

		if (!ValidateOptionalStream(mDepot, request.FindQuery("stream"), stream, response))
		{
			return true;
		}

		const StringView file_path = TrimSlashes(request.FindQuery("path").Trimmed());

		if (file_path.IsEmpty() || !ValidateStreamPath(file_path).has_value())
		{
			SendJSONError(response, 400, "Bad Request", "Invalid or missing file path");

			return true;
		}

		RevisionSelector selector = RevisionHead{};
		uint64 change_num = 0;

		if (ParseUInt64Param(request.FindQuery("change"), change_num) && change_num > 0)
		{
			selector = RevisionAtChange{ChangeId(change_num)};
		}

		DepotResult<DepotRevision> revision = mDepot.ResolveRevision(stream.Id, file_path, selector);

		if (!revision.has_value())
		{
			SendDepotError(response, revision.error());

			return true;
		}

		if (revision->Size > kMaxRawStreamBytes)
		{
			SendJSONError(response, 413, "Payload Too Large", "File exceeds the web streaming limit");

			return true;
		}

		const bool force_download = request.FindQuery("download") == "1";
		bool is_image = false;
		bool is_svg = false;
		const StringView content_type = ContentTypeForFile(revision->Path.View(), revision->Type, is_image, is_svg);

		Array<HttpPair> headers;
		headers.PushBack(HttpPair{String("Cache-Control"), String("private, max-age=60")});
		headers.PushBack(HttpPair{String("Content-Security-Policy"), String("sandbox")});

		if (force_download || (!is_image && revision->Type.Base != EFileTypeBase::Text))
		{
			const String safe_name = MakeSafeFileName(FileNameOf(revision->Path.View()), "file");
			headers.PushBack(HttpPair{String("Content-Disposition"), Format("attachment; filename=\"{}\"", safe_name)});
		}

		if (revision->Size == 0)
		{
			(void)response.Send(200, "OK", content_type, ConstByteView(), headers);

			return true;
		}

		Array<ContentHash> ids;
		ids.PushBack(revision->Content);
		bool stream_started = false;
		bool failed = false;
		String failure_message;

		DepotResult<> walked = mDepot.ForEachChunkList(ids, [&](const ChunkedContent& content) -> Result<> {
			CR_TRY(response.BeginStream(200, "OK", content_type, content.Size, headers));
			stream_started = true;

			if (response.IsHead())
			{
				return {};
			}

			for (const ContentChunk& chunk : content.Chunks)
			{
				CR_TRY_ASSIGN(Optional<ByteBuffer> decoded, mStore.GetDecoded(chunk.Hash));

				if (!decoded.HasValue())
				{
					return CR_MAKE_ERROR("Missing chunk in store");
				}

				CR_TRY(response.WriteChunk(ConstByteView(decoded->Data(), decoded->Size())));
			}

			return {};
		});

		if (!walked.has_value())
		{
			failed = true;
			failure_message = walked.error().Message();
		}

		if (failed && !stream_started)
		{
			SendJSONError(response, 500, "Internal Server Error", failure_message.View());
		}

		return true;
	}

	if (path == "/api/opened")
	{
		DepotStream stream;

		if (!ValidateOptionalStream(mDepot, request.FindQuery("stream"), stream, response))
		{
			return true;
		}

		JSONArray list;
		DepotResult<> walked = mDepot.ForEachStreamOpened(stream.Id, [&](const DepotStreamOpenedFile& entry) -> Result<> {
			JSONObject obj;
			obj.Set("path", entry.File.Path);
			obj.Set("action", ActionName(entry.File.Action));
			obj.Set("type", entry.File.Type.ToString());
			obj.Set("isExclusive", entry.File.Type.HasFlag(EFileTypeFlags::Exclusive));
			obj.Set("pendingChange", std::to_underlying(entry.File.Change));
			obj.Set("baseChange", std::to_underlying(entry.File.BaseChange));
			obj.Set("workspace", entry.WorkspaceName);
			obj.Set("owner", entry.OwnerName);
			obj.Set("locked", entry.File.bLocked);
			obj.Set("lockUser", entry.File.LockUserName);
			obj.Set("lockWorkspace", entry.File.LockWorkspaceName);
			obj.Set("lockTime", entry.File.LockTime);
			obj.Set("needsResolve", entry.File.bNeedsResolve);
			list.PushBack(JSONValue(std::move(obj)));

			return {};
		});

		if (!walked.has_value())
		{
			SendDepotError(response, walked.error());

			return true;
		}

		JSONObject body;
		body.Set("stream", stream.Root);
		body.Set("opened", JSONValue(std::move(list)));
		SendJSON(response, 200, "OK", JSONValue(std::move(body)));

		return true;
	}

	SendJSONError(response, 404, "Not Found", "Unknown API endpoint");

	return true;
}

} // namespace CR
