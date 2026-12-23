// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/ClientResult.hpp>

namespace CR {

struct LogoutResult
{
	bool bHadToken = false;
	bool bReachedServer = false;
	bool bRevoked = false;
};

ClientResult<LogoutResult> LogoutFromServer(StringView server, StringView credentials_path = {});

} // namespace CR
