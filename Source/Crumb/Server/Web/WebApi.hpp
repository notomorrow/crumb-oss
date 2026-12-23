// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Crumb/Server/Web/HttpServer.hpp>

namespace CR {

class ChunkStore;
class Depot;

struct WebApiSettings
{
	bool bRequireAuth = true;
};

class WebApi
{
public:
	WebApi(Depot& depot, ChunkStore& store, const WebApiSettings& settings = {});

	bool Handle(const HttpRequest& request, HttpResponseWriter& response) const;

private:
	Depot& mDepot;
	ChunkStore& mStore;
	WebApiSettings mSettings;
};

} // namespace CR
