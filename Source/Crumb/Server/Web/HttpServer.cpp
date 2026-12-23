// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Web/HttpServer.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Net/NetSocketTCP.hpp>
#include <Core/TextParsing.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/Scheduler.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Time.hpp>
#include <Crumb/Server/ServerLog.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace CR {

namespace {

constexpr uint32 kAcceptPollMilliseconds = 100;
constexpr uint32 kReadPollMilliseconds = 100;
constexpr int32 kListenBacklog = 64;
constexpr size_t kMaxStaticFileBytes = 8 * 1024 * 1024;

bool IsHexDigit(char c, uint8& out_value)
{
	if (c >= '0' && c <= '9')
	{
		out_value = static_cast<uint8>(c - '0');

		return true;
	}

	if (c >= 'a' && c <= 'f')
	{
		out_value = static_cast<uint8>(10 + (c - 'a'));

		return true;
	}

	if (c >= 'A' && c <= 'F')
	{
		out_value = static_cast<uint8>(10 + (c - 'A'));

		return true;
	}

	return false;
}

bool UrlDecode(StringView input, bool plus_as_space, String& out_decoded)
{
	out_decoded.Clear();
	out_decoded.Reserve(input.Size());

	for (size_t index = 0; index < input.Size(); ++index)
	{
		const char ch = input[index];

		if (ch == '+' && plus_as_space)
		{
			out_decoded.PushBack(' ');
			continue;
		}

		if (ch == '%')
		{
			if (index + 2 >= input.Size())
			{
				return false;
			}

			uint8 high = 0;
			uint8 low = 0;

			if (!IsHexDigit(input[index + 1], high) || !IsHexDigit(input[index + 2], low))
			{
				return false;
			}

			const char byte = static_cast<char>((high << 4) | low);

			if (byte == '\0')
			{
				return false;
			}

			out_decoded.PushBack(byte);
			index += 2;
			continue;
		}

		if (ch == '\0')
		{
			return false;
		}

		out_decoded.PushBack(ch);
	}

	return true;
}

void ParseQueryString(StringView query, Array<HttpPair>& out_pairs)
{
	size_t offset = 0;

	while (offset < query.Size())
	{
		const size_t amp = query.Find('&', offset);
		const StringView part = amp == kInvalidIndex ? query.Substring(offset) : query.Substring(offset, amp - offset);
		offset = amp == kInvalidIndex ? query.Size() : amp + 1;

		if (part.IsEmpty())
		{
			continue;
		}

		const size_t eq = part.Find('=');
		const StringView raw_name = eq == kInvalidIndex ? part : part.Substring(0, eq);
		const StringView raw_value = eq == kInvalidIndex ? StringView() : part.Substring(eq + 1);

		HttpPair pair;

		if (!UrlDecode(raw_name, true, pair.Name) || !UrlDecode(raw_value, true, pair.Value))
		{
			continue;
		}

		out_pairs.PushBack(std::move(pair));
	}
}

bool ParseContentLength(StringView text, size_t& out_length)
{
	const StringView trimmed = text.Trimmed();

	if (trimmed.IsEmpty())
	{
		return false;
	}

	uint64 parsed = 0;

	if (!ParseNumberText(trimmed, parsed))
	{
		return false;
	}

	out_length = static_cast<size_t>(parsed);

	return true;
}

StringView MimeTypeForPath(StringView path)
{
	const String key = MakePathKey(path);
	const StringView view = key.View();

	if (view.EndsWith(".html") || view.EndsWith(".htm"))
	{
		return "text/html; charset=utf-8";
	}

	if (view.EndsWith(".js") || view.EndsWith(".mjs"))
	{
		return "application/javascript; charset=utf-8";
	}

	if (view.EndsWith(".css"))
	{
		return "text/css; charset=utf-8";
	}

	if (view.EndsWith(".json"))
	{
		return "application/json; charset=utf-8";
	}

	if (view.EndsWith(".svg"))
	{
		return "image/svg+xml";
	}

	if (view.EndsWith(".png"))
	{
		return "image/png";
	}

	if (view.EndsWith(".jpg") || view.EndsWith(".jpeg"))
	{
		return "image/jpeg";
	}

	if (view.EndsWith(".gif"))
	{
		return "image/gif";
	}

	if (view.EndsWith(".webp"))
	{
		return "image/webp";
	}

	if (view.EndsWith(".ico"))
	{
		return "image/x-icon";
	}

	if (view.EndsWith(".woff2"))
	{
		return "font/woff2";
	}

	if (view.EndsWith(".txt") || view.EndsWith(".md"))
	{
		return "text/plain; charset=utf-8";
	}

	return "application/octet-stream";
}

bool HasSafeStaticSegments(StringView path)
{
	if (path.Find('\\') != kInvalidIndex || path.Find('\0') != kInvalidIndex)
	{
		return false;
	}

	size_t offset = 0;

	while (offset < path.Size())
	{
		const size_t slash = path.Find('/', offset);
		const StringView segment = slash == kInvalidIndex ? path.Substring(offset) : path.Substring(offset, slash - offset);
		offset = slash == kInvalidIndex ? path.Size() : slash + 1;

		if (segment.IsEmpty() || segment == "." || segment == "..")
		{
			return false;
		}
	}

	return true;
}

class SocketResponseWriter final : public HttpResponseWriter
{
public:
	SocketResponseWriter(NetSocketTCP& socket, bool is_head) : mSocket(socket), mbHead(is_head) {}

	Result<> Send(
		uint16 status,
		StringView reason,
		StringView content_type,
		ConstByteView body,
		const Array<HttpPair>& extra_headers) override
	{
		CR_TRY(SendHeaders(status, reason, content_type, body.Size(), extra_headers));

		if (mbHead || body.IsEmpty())
		{
			return {};
		}

		return mSocket.SendAll(body);
	}

	Result<> BeginStream(
		uint16 status,
		StringView reason,
		StringView content_type,
		uint64 content_length,
		const Array<HttpPair>& extra_headers) override
	{
		return SendHeaders(status, reason, content_type, content_length, extra_headers);
	}

	Result<> WriteChunk(ConstByteView bytes) override
	{
		if (mbHead || bytes.IsEmpty())
		{
			return {};
		}

		return mSocket.SendAll(bytes);
	}

	bool IsHead() const override
	{
		return mbHead;
	}

	bool HasSentHeaders() const
	{
		return mbHeadersSent;
	}

private:
	Result<> SendHeaders(
		uint16 status,
		StringView reason,
		StringView content_type,
		uint64 content_length,
		const Array<HttpPair>& extra_headers)
	{
		if (mbHeadersSent)
		{
			return CR_MAKE_ERROR("HTTP response headers were already sent");
		}

		mbHeadersSent = true;
		String header = Format(
			"HTTP/1.1 {} {}\r\n"
			"Content-Type: {}\r\n"
			"Content-Length: {}\r\n"
			"Connection: close\r\n"
			"X-Content-Type-Options: nosniff\r\n"
			"Referrer-Policy: no-referrer\r\n",
			status,
			reason,
			content_type,
			content_length);

		for (const HttpPair& pair : extra_headers)
		{
			header.Append(pair.Name.View());
			header.Append(": ");
			header.Append(pair.Value.View());
			header.Append("\r\n");
		}

		header.Append("\r\n");

		return mSocket.SendAll(ConstByteView(reinterpret_cast<const std::byte*>(header.Data()), header.Size()));
	}

	NetSocketTCP& mSocket;
	bool mbHead = false;
	bool mbHeadersSent = false;
};

void SendSimpleText(HttpResponseWriter& response, uint16 status, StringView reason, StringView message)
{
	(void)response.Send(
		status,
		reason,
		"text/plain; charset=utf-8",
		ConstByteView(reinterpret_cast<const std::byte*>(message.Data()), message.Size()));
}

void ServeStaticFile(StringView static_root, const HttpRequest& request, HttpResponseWriter& response)
{
	StringView relative = request.Path.View();

	if (relative.StartsWith("/"))
	{
		relative = relative.Substring(1);
	}

	if (relative.IsEmpty())
	{
		relative = "index.html";
	}

	if (!HasSafeStaticSegments(relative))
	{
		SendSimpleText(response, 404, "Not Found", "Not found\n");

		return;
	}

	const String candidate = JoinPath(static_root, relative);

	if (!IsPathInsideFolder(candidate.View(), static_root) || !FileExists(candidate.View()))
	{
		SendSimpleText(response, 404, "Not Found", "Not found\n");

		return;
	}

	Result<uint64> size = GetFileSize(candidate.View());

	if (!size.has_value() || *size > kMaxStaticFileBytes)
	{
		SendSimpleText(response, 404, "Not Found", "Not found\n");

		return;
	}

	Result<ByteBuffer> bytes = ReadFileBytes(candidate.View(), 0, *size);

	if (!bytes.has_value())
	{
		SendSimpleText(response, 500, "Internal Server Error", "Failed to read file\n");

		return;
	}

	const StringView mime = MimeTypeForPath(relative);
	Array<HttpPair> headers;

	if (mime.StartsWith("text/html"))
	{
		headers.PushBack(HttpPair{String("Content-Security-Policy"), String("default-src 'self'; img-src 'self' data:; style-src 'self' 'unsafe-inline'; script-src 'self'; frame-ancestors 'none'")});
		headers.PushBack(HttpPair{String("Cache-Control"), String("no-cache")});
	}
	else if (mime == "image/svg+xml")
	{
		headers.PushBack(HttpPair{String("Content-Security-Policy"), String("sandbox")});
		headers.PushBack(HttpPair{String("Cache-Control"), String("public, max-age=300")});
	}
	else
	{
		headers.PushBack(HttpPair{String("Cache-Control"), String("no-cache")});
	}

	(void)response.Send(200, "OK", mime, ConstByteView(bytes->Data(), bytes->Size()), headers);
}

class HttpConnectionThread final : public Thread<Scheduler>
{
public:
	HttpConnectionThread(
		NetSocketTCP socket,
		const HttpRequestHandler& handler,
		StringView static_root,
		const std::atomic<bool>& stopping)
		: Thread<Scheduler>(ThreadId("HttpConn", ThreadCategory::None)),
		  mSocket(std::move(socket)),
		  mHandler(handler),
		  mStaticRoot(static_root),
		  mStopping(stopping)
	{
		(void)mSocket.SetSendTimeout(HttpServer::kWriteTimeoutMilliseconds);
	}

	void ShutdownSocket()
	{
		UniqueLock lock(mCloseLock);
		mSocket.Shutdown();
	}

protected:
	void operator()() override
	{
		HandleConnection();
		UniqueLock lock(mCloseLock);
		mSocket.Close();
	}

private:
	Result<String> ReadRequest(size_t& out_status_error)
	{
		out_status_error = 400;
		const uint64 started = NowMilliseconds();
		String buffer;
		buffer.Reserve(1024);
		std::array<std::byte, 2048> temp{};
		size_t header_end = kInvalidIndex;

		while (header_end == kInvalidIndex)
		{
			if (mStopping.load(std::memory_order_acquire))
			{
				return CR_MAKE_ERROR("Stopping");
			}

			if (NowMilliseconds() - started >= HttpServer::kReadTimeoutMilliseconds)
			{
				out_status_error = 408;

				return CR_MAKE_ERROR("Timed out reading request");
			}

			Result<bool> readable = mSocket.WaitReadable(kReadPollMilliseconds);

			if (!readable.has_value())
			{
				return readable.error();
			}

			if (!*readable)
			{
				continue;
			}

			Result<size_t> count = mSocket.Receive(ByteView(temp.data(), temp.size()));

			if (!count.has_value())
			{
				return count.error();
			}

			if (*count == 0)
			{
				return CR_MAKE_ERROR("Connection closed");
			}

			buffer.Append(StringView(reinterpret_cast<const char*>(temp.data()), *count));
			header_end = buffer.View().Find("\r\n\r\n");

			if (header_end == kInvalidIndex && buffer.Size() > HttpServer::kMaxRequestLineBytes + HttpServer::kMaxHeaderBytes)
			{
				out_status_error = 431;

				return CR_MAKE_ERROR("Request headers too large");
			}
		}

		return buffer;
	}

	bool ParseRequest(String& raw, HttpRequest& out_request, uint16& out_error_status, StringView& out_error_message)
	{
		const size_t header_end = raw.View().Find("\r\n\r\n");

		if (header_end == kInvalidIndex)
		{
			out_error_status = 400;
			out_error_message = "Malformed request";

			return false;
		}

		const StringView header_block = raw.View().Substring(0, header_end);
		const size_t first_line_end = header_block.Find("\r\n");
		const StringView request_line =
			first_line_end == kInvalidIndex ? header_block : header_block.Substring(0, first_line_end);

		if (request_line.Size() > HttpServer::kMaxRequestLineBytes)
		{
			out_error_status = 414;
			out_error_message = "Request line too long";

			return false;
		}

		const size_t first_space = request_line.Find(' ');
		const size_t second_space = first_space == kInvalidIndex ? kInvalidIndex : request_line.Find(' ', first_space + 1);

		if (first_space == kInvalidIndex || second_space == kInvalidIndex)
		{
			out_error_status = 400;
			out_error_message = "Malformed request line";

			return false;
		}

		const StringView method = request_line.Substring(0, first_space);
		const StringView target = request_line.Substring(first_space + 1, second_space - first_space - 1);
		const StringView version = request_line.Substring(second_space + 1);

		if (!version.StartsWith("HTTP/1."))
		{
			out_error_status = 505;
			out_error_message = "HTTP version not supported";

			return false;
		}

		out_request.Method = String(method);

		const size_t question = target.Find('?');
		const StringView raw_path = question == kInvalidIndex ? target : target.Substring(0, question);
		const StringView raw_query = question == kInvalidIndex ? StringView() : target.Substring(question + 1);

		if (raw_path.IsEmpty() || raw_path[0] != '/' || !UrlDecode(raw_path, false, out_request.Path))
		{
			out_error_status = 400;
			out_error_message = "Invalid request target";

			return false;
		}

		ParseQueryString(raw_query, out_request.Query);

		size_t content_length = 0;

		if (first_line_end != kInvalidIndex)
		{
			size_t offset = first_line_end + 2;

			while (offset < header_block.Size())
			{
				if (out_request.Headers.Size() >= HttpServer::kMaxHeaderCount)
				{
					out_error_status = 431;
					out_error_message = "Too many headers";

					return false;
				}

				const size_t line_end = header_block.Find("\r\n", offset);
				const StringView line =
					line_end == kInvalidIndex ? header_block.Substring(offset) : header_block.Substring(offset, line_end - offset);
				offset = line_end == kInvalidIndex ? header_block.Size() : line_end + 2;

				const size_t colon = line.Find(':');

				if (colon == kInvalidIndex)
				{
					out_error_status = 400;
					out_error_message = "Malformed header";

					return false;
				}

				const StringView name = line.Substring(0, colon).Trimmed();
				const StringView value = line.Substring(colon + 1).Trimmed();

				if (EqualsIgnoreAsciiCase(name, "Transfer-Encoding"))
				{
					out_error_status = 400;
					out_error_message = "Chunked request bodies are not supported";

					return false;
				}

				if (EqualsIgnoreAsciiCase(name, "Content-Length"))
				{
					if (!ParseContentLength(value, content_length) || content_length > HttpServer::kMaxBodyBytes)
					{
						out_error_status = 413;
						out_error_message = "Request body too large";

						return false;
					}
				}

				out_request.Headers.PushBack(HttpPair{String(name), String(value)});
			}
		}

		if (content_length > 0)
		{
			const size_t body_offset = header_end + 4;
			out_request.Body = String(raw.View().Substring(body_offset));
			const uint64 started = NowMilliseconds();
			std::array<std::byte, 1024> temp{};

			while (out_request.Body.Size() < content_length)
			{
				if (mStopping.load(std::memory_order_acquire))
				{
					out_error_status = 503;
					out_error_message = "Server stopping";

					return false;
				}

				if (NowMilliseconds() - started >= HttpServer::kReadTimeoutMilliseconds)
				{
					out_error_status = 408;
					out_error_message = "Timed out reading body";

					return false;
				}

				Result<bool> readable = mSocket.WaitReadable(kReadPollMilliseconds);

				if (!readable.has_value())
				{
					out_error_status = 400;
					out_error_message = "Read error";

					return false;
				}

				if (!*readable)
				{
					continue;
				}

				const size_t remaining = content_length - out_request.Body.Size();
				Result<size_t> count = mSocket.Receive(ByteView(temp.data(), std::min(remaining, temp.size())));

				if (!count.has_value() || *count == 0)
				{
					out_error_status = 400;
					out_error_message = "Incomplete request body";

					return false;
				}

				out_request.Body.Append(StringView(reinterpret_cast<const char*>(temp.data()), *count));
			}

			if (out_request.Body.Size() > content_length)
			{
				out_request.Body.Resize(content_length);
			}
		}

		return true;
	}

	void HandleConnection()
	{
		size_t read_status = 400;
		Result<String> raw = ReadRequest(read_status);

		if (!raw.has_value())
		{
			if (read_status == 408 || read_status == 431)
			{
				SocketResponseWriter writer(mSocket, false);
				SendSimpleText(
					writer,
					static_cast<uint16>(read_status),
					read_status == 408 ? "Request Timeout" : "Request Header Fields Too Large",
					raw.error().Message());
			}

			return;
		}

		HttpRequest request;
		uint16 error_status = 400;
		StringView error_message = "Bad Request";

		if (!ParseRequest(*raw, request, error_status, error_message))
		{
			SocketResponseWriter writer(mSocket, false);
			SendSimpleText(writer, error_status, "Error", error_message);

			return;
		}

		const bool is_head = request.Method.View() == "HEAD";
		SocketResponseWriter writer(mSocket, is_head);

		if (mHandler && mHandler(request, writer))
		{
			return;
		}

		if (request.Method.View() != "GET" && !is_head)
		{
			SendSimpleText(writer, 405, "Method Not Allowed", "Method not allowed\n");

			return;
		}

		if (!mStaticRoot.IsEmpty() && !request.Path.View().StartsWith("/api/"))
		{
			ServeStaticFile(mStaticRoot.View(), request, writer);

			return;
		}

		SendSimpleText(writer, 404, "Not Found", "Not found\n");
	}

	NetSocketTCP mSocket;
	const HttpRequestHandler& mHandler;
	String mStaticRoot;
	const std::atomic<bool>& mStopping;
	SpinLock mCloseLock;
};

} // namespace

StringView HttpRequest::FindHeader(StringView name) const
{
	for (const HttpPair& pair : Headers)
	{
		if (EqualsIgnoreAsciiCase(pair.Name.View(), name))
		{
			return pair.Value.View();
		}
	}

	return {};
}

StringView HttpRequest::FindQuery(StringView name) const
{
	for (const HttpPair& pair : Query)
	{
		if (pair.Name.View() == name)
		{
			return pair.Value.View();
		}
	}

	return {};
}

bool HttpRequest::HasQuery(StringView name) const
{
	for (const HttpPair& pair : Query)
	{
		if (pair.Name.View() == name)
		{
			return true;
		}
	}

	return false;
}

StringView HttpRequest::FindCookie(StringView name) const
{
	const StringView header = FindHeader("Cookie");

	if (header.IsEmpty())
	{
		return {};
	}

	size_t offset = 0;

	while (offset < header.Size())
	{
		const size_t semi = header.Find(';', offset);
		const StringView part = (semi == kInvalidIndex ? header.Substring(offset) : header.Substring(offset, semi - offset)).Trimmed();
		offset = semi == kInvalidIndex ? header.Size() : semi + 1;

		const size_t eq = part.Find('=');

		if (eq == kInvalidIndex)
		{
			continue;
		}

		if (part.Substring(0, eq).Trimmed() == name)
		{
			return part.Substring(eq + 1).Trimmed();
		}
	}

	return {};
}

class HttpServerState
{
public:
	class AcceptThread final : public Thread<Scheduler>
	{
	public:
		explicit AcceptThread(HttpServerState& state)
			: Thread<Scheduler>(ThreadId("HttpAccept", ThreadCategory::None)), mState(state)
		{
		}

	protected:
		void operator()() override
		{
			mState.AcceptLoop();
		}

	private:
		HttpServerState& mState;
	};

	Result<> Start(const HttpServerSettings& settings, HttpRequestHandler handler)
	{
		mHandler = std::move(handler);
		mStaticRoot = settings.StaticRoot;
		mMaxConnections = settings.MaxConnections;

		if (settings.bLoopbackOnly)
		{
			CR_TRY(mListener.Listen(settings.Port, true, kListenBacklog));
		}
		else
		{
			Result<> dual = mListener.ListenIPv6(settings.Port, false, kListenBacklog);

			if (!dual.has_value())
			{
				CR_TRY(mListener.Listen(settings.Port, false, kListenBacklog));
			}
		}

		mAccept = MakeUnique<AcceptThread>(*this);
		mAccept->Start();

		if (!mStaticRoot.IsEmpty())
		{
			gLogServer.Info("Web server listening on port {}, static root {}", mListener.GetLocalPort(), mStaticRoot.View());
		}
		else
		{
			gLogServer.Info("Web API server listening on port {}", mListener.GetLocalPort());
		}

		return {};
	}

	uint16 GetPort() const
	{
		return mListener.GetLocalPort();
	}

	bool IsAccepting() const
	{
		return mAccept != nullptr && mAccept->IsRunning();
	}

	void Stop()
	{
		mbStopping.store(true, std::memory_order_release);

		if (mAccept != nullptr)
		{
			mAccept->Stop();
			mAccept->Join();
			mAccept = nullptr;
		}

		for (UniquePtr<HttpConnectionThread>& connection : mConnections)
		{
			connection->Stop();
			connection->ShutdownSocket();
		}

		for (UniquePtr<HttpConnectionThread>& connection : mConnections)
		{
			connection->Join();
		}

		mConnections.Clear();
		mListener.Close();
	}

private:
	void AcceptLoop()
	{
		while (!mbStopping.load(std::memory_order_acquire))
		{
			ReapFinished();
			Result<bool> waiting = mListener.WaitReadable(kAcceptPollMilliseconds);

			if (!waiting.has_value())
			{
				gLogServer.Error("The web server stopped accepting connections: {}", waiting.error().Message());

				return;
			}

			if (!*waiting)
			{
				continue;
			}

			Result<NetSocketTCP> accepted = mListener.Accept();

			if (!accepted.has_value())
			{
				continue;
			}

			ReapFinished();

			if (mMaxConnections != 0 && mConnections.Size() >= mMaxConnections)
			{
				accepted->Close();
				continue;
			}

			UniquePtr<HttpConnectionThread> connection =
				MakeUnique<HttpConnectionThread>(std::move(*accepted), mHandler, mStaticRoot.View(), mbStopping);
			connection->Start();
			mConnections.PushBack(std::move(connection));
		}
	}

	void ReapFinished()
	{
		for (size_t index = 0; index < mConnections.Size();)
		{
			if (mConnections[index]->IsRunning())
			{
				++index;
				continue;
			}

			mConnections[index]->Join();
			mConnections[index] = std::move(mConnections.Back());
			mConnections.PopBack();
		}
	}

	HttpRequestHandler mHandler;
	String mStaticRoot;
	uint32 mMaxConnections = 64;
	NetSocketTCP mListener;
	std::atomic<bool> mbStopping = false;
	UniquePtr<AcceptThread> mAccept;
	Array<UniquePtr<HttpConnectionThread>> mConnections;
};

HttpServer::HttpServer() = default;

HttpServer::~HttpServer()
{
	Stop();
}

Result<> HttpServer::Start(const HttpServerSettings& settings, HttpRequestHandler handler)
{
	if (mpState != nullptr)
	{
		return CR_MAKE_ERROR("The web server is already running");
	}

	mpState = MakeUnique<HttpServerState>();
	Result<> started = mpState->Start(settings, std::move(handler));

	if (!started.has_value())
	{
		mpState->Stop();
		mpState = nullptr;
	}

	return started;
}

uint16 HttpServer::GetPort() const
{
	return mpState != nullptr ? mpState->GetPort() : 0;
}

bool HttpServer::IsRunning() const
{
	return mpState != nullptr && mpState->IsAccepting();
}

void HttpServer::Stop()
{
	if (mpState == nullptr)
	{
		return;
	}

	mpState->Stop();
	mpState = nullptr;
}

} // namespace CR
