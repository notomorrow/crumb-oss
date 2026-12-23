// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Connection.hpp>

namespace CR {

class Workspace;

ClientResult<String> FindServerToken(StringView server, StringView credentials_path = {});
ClientResult<Connection> ConnectWorkspace(const Workspace& workspace, StringView credentials_path = {});

ClientResult<> Login(StringView server, StringView token, StringView credentials_path, String& out_user_name);
ClientResult<bool> Logout(StringView server, StringView credentials_path);

} // namespace CR
