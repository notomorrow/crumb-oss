// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Utilities/Optional.hpp>

namespace CR {

inline constexpr StringView kCredentialsFolderVariable = "CRUMB_CONFIG_FOLDER";

struct ServerCredential
{
	String Server;
	String Token;
};

class Credentials
{
public:
	static constexpr StringView kFileName = "Credentials.txt";

	static Result<String> GetDefaultPath();

	static Result<Credentials> Load(StringView path);
	static Result<Credentials> LoadDefault();

	Result<> Save(StringView path) const;

	Optional<String> FindToken(StringView server) const;
	void SetToken(StringView server, StringView token);
	bool RemoveToken(StringView server);

	CR_FORCEINLINE const Array<ServerCredential>& GetEntries() const
	{
		return mEntries;
	}

	static Result<Credentials> Parse(StringView text);

	String ToText() const;

private:
	Array<ServerCredential> mEntries;
};

} // namespace CR
