// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/LoginApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/Session.hpp>

#include <cstdio>
#include <cstdlib>

namespace CR::Cli {

namespace {

constexpr size_t kMaxStdinTokenBytes = 4096;

Arg<String> gArgLoginServer("LoginApplet.Server", "", "The server, host:port");
Arg<String> gArgLoginToken("LoginApplet.Token", "", "The token, '-' to read it from standard input, or leave unset to read CRUMB_TOKEN");

Result<String> ReadTokenFromStdin()
{
	String raw;
	char chunk[256];

	while (raw.Size() < kMaxStdinTokenBytes)
	{
		const size_t wanted = std::min(sizeof(chunk), kMaxStdinTokenBytes - raw.Size());
		const size_t read = std::fread(chunk, 1, wanted, stdin);

		if (read > 0)
		{
			raw.Append(StringView(chunk, read));
		}

		if (read < wanted)
		{
			if (std::ferror(stdin) != 0)
			{
				return CR_MAKE_ERROR("Standard input couldn't be read");
			}

			break;
		}
	}

	const StringView trimmed = raw.View().Trimmed();

	if (trimmed.IsEmpty())
	{
		return CR_MAKE_ERROR("Standard input had no token");
	}

	return String(trimmed);
}

} // namespace

Result<void> LoginApplet::Run()
{
	if (!GetPositionalWords().IsEmpty() || gArgLoginServer.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb login -Server host:port [-Token <token>|-] (or set CRUMB_TOKEN)");
	}

	String token = gArgLoginToken.Get();

	if (token.View() == "-")
	{
		CR_TRY_ASSIGN(token, ReadTokenFromStdin());
	}
	else if (token.IsEmpty())
	{
		String env_value;
#if CR_PLATFORM_WINDOWS
		char* raw = nullptr;
		size_t length = 0;

		if (_dupenv_s(&raw, &length, "CRUMB_TOKEN") == 0 && raw != nullptr)
		{
			env_value = String(StringView(raw).Trimmed());
			std::free(raw);
		}
#else
		if (const char* raw = std::getenv("CRUMB_TOKEN"); raw != nullptr)
		{
			env_value = String(StringView(raw).Trimmed());
		}
#endif

		if (env_value.IsEmpty())
		{
			return CR_MAKE_ERROR("Usage: crumb login -Server host:port [-Token <token>|-] (or set CRUMB_TOKEN)");
		}

		token = std::move(env_value);
	}

	String user_name;
	CR_TRY(FromClient(Login(gArgLoginServer.Get().View(), token.View(), StringView(), user_name)));
	const OutputLine line{String("logged-in"), gArgLoginServer.Get(), Format("as {}", user_name)};

	return WriteOutputLines(Span<const OutputLine>(&line, 1));
}

CR_DEFINE_APPLET(LoginApplet)

} // namespace CR::Cli
