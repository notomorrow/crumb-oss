// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <atomic>

namespace CR {

class HttpServerState;

struct HttpPair
{
	String Name;
	String Value;
};

struct HttpRequest
{
	String Method;
	String Path;
	Array<HttpPair> Query;
	Array<HttpPair> Headers;
	String Body;

	StringView FindHeader(StringView name) const;

	StringView FindQuery(StringView name) const;

	bool HasQuery(StringView name) const;

	StringView FindCookie(StringView name) const;
};

class HttpResponseWriter
{
public:
	virtual ~HttpResponseWriter() = default;

	virtual Result<> Send(
		uint16 status,
		StringView reason,
		StringView content_type,
		ConstByteView body,
		const Array<HttpPair>& extra_headers = {}) = 0;

	virtual Result<> BeginStream(
		uint16 status,
		StringView reason,
		StringView content_type,
		uint64 content_length,
		const Array<HttpPair>& extra_headers = {}) = 0;

	virtual Result<> WriteChunk(ConstByteView bytes) = 0;

	virtual bool IsHead() const = 0;
};

using HttpRequestHandler = Function<bool(const HttpRequest& request, HttpResponseWriter& response)>;

struct HttpServerSettings
{
	uint16 Port = 0;
	bool bLoopbackOnly = true;
	uint32 MaxConnections = 64;
	String StaticRoot;
};

class HttpServer
{
public:
	HttpServer();
	~HttpServer();

	HttpServer(const HttpServer&) = delete;
	HttpServer& operator=(const HttpServer&) = delete;

	Result<> Start(const HttpServerSettings& settings, HttpRequestHandler handler);

	uint16 GetPort() const;

	bool IsRunning() const;

	void Stop();

	static constexpr size_t kMaxRequestLineBytes = 8 * 1024;
	static constexpr size_t kMaxHeaderCount = 64;
	static constexpr size_t kMaxHeaderBytes = 16 * 1024;
	static constexpr size_t kMaxBodyBytes = 4 * 1024;
	static constexpr uint32 kReadTimeoutMilliseconds = 15 * 1000;
	static constexpr uint32 kWriteTimeoutMilliseconds = 30 * 1000;

private:
	UniquePtr<HttpServerState> mpState;
};

} // namespace CR
