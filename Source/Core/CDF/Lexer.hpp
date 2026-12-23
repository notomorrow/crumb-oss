// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/CDF/CompilerError.hpp>
#include <Core/CDF/Token.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Utilities/Optional.hpp>

namespace CR {

using CDFIncludeLoader = FunctionRef<Optional<String>(StringView path)>;

class Lexer
{
public:
	Lexer(TokenStream& token_stream, ErrorList& error_list, CDFIncludeLoader include_loader = nullptr);

	void Analyze(StringView source, StringView file_name);

	static String ResolveIncludePath(StringView including_file, StringView path);

private:
	struct Cursor;

	void AnalyzeFile(StringView source, const String* file_name);
	void PushToken(Cursor& cursor, Token&& token);
	void ReadNumber(Cursor& cursor);
	bool ReadString(Cursor& cursor, Token& out_token);
	void ReadIdentifier(Cursor& cursor);
	void ReadInclude(Cursor& cursor);

	TokenStream& mTokenStream;
	ErrorList& mErrorList;
	CDFIncludeLoader mIncludeLoader;
	Array<String> mOpenFiles;
	size_t mIncludeCount = 0;
	size_t mIncludedBytes = 0;
	bool mbIncludedBytesReported = false;
};

} // namespace CR
