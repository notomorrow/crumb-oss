// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/CDF/Lexer.hpp>

#include <Core/Bits.hpp>
#include <Core/IO/Path.hpp>

namespace CR {

namespace {

constexpr size_t kMaxIncludeDepth = 32;

constexpr size_t kMaxIncludes = 4096;

constexpr size_t kMaxIncludedBytes = 4 * kMiB;

bool IsIdentifierStart(char character)
{
	return IsIdentifierStartCharacter(character) || character == '$';
}

bool ContinuesFloat(char after_dot, char second, char third)
{
	if (IsDigitCharacter(after_dot) || !IsIdentifierStart(after_dot))
	{
		return true;
	}

	if (after_dot == 'f')
	{
		return !IsIdentifierCharacter(second);
	}

	const bool exponent = after_dot == 'e' || after_dot == 'E';
	const bool signed_digits = (second == '+' || second == '-') && IsDigitCharacter(third);

	return exponent && (IsDigitCharacter(second) || signed_digits);
}

bool EndsPathPart(char character)
{
	return IsIdentifierCharacter(character) || character == ']';
}

ETokenClass SingleCharClass(char character)
{
	switch (character)
	{
	case ',':
		return ETokenClass::Comma;
	case ';':
		return ETokenClass::Semicolon;
	case ':':
		return ETokenClass::Colon;
	case '.':
		return ETokenClass::Dot;
	case '=':
		return ETokenClass::Equals;
	case '|':
		return ETokenClass::Pipe;
	case '-':
		return ETokenClass::Minus;
	case '(':
		return ETokenClass::OpenParenth;
	case ')':
		return ETokenClass::CloseParenth;
	case '[':
		return ETokenClass::OpenBracket;
	case ']':
		return ETokenClass::CloseBracket;
	case '{':
		return ETokenClass::OpenBrace;
	case '}':
		return ETokenClass::CloseBrace;
	default:
		return ETokenClass::Empty;
	}
}

} // namespace

struct Lexer::Cursor
{
	StringView Source;
	size_t Position = 0;
	const String* pFileName = nullptr;
	int32 Line = 1;
	int32 Column = 1;
	bool bFileStart = true;

public:
	bool AtEnd() const
	{
		return Position >= Source.Size();
	}

	char Peek(size_t offset = 0) const
	{
		return Position + offset < Source.Size() ? Source[Position + offset] : '\0';
	}

	char Previous() const
	{
		return Position > 0 ? Source[Position - 1] : '\0';
	}

	char Advance()
	{
		const char character = Source[Position++];

		if (character == '\n')
		{
			++Line;
			Column = 1;
		}
		else
		{
			++Column;
		}

		return character;
	}

	SourceLocation Location() const
	{
		return SourceLocation{pFileName, Line, Column};
	}
};

Lexer::Lexer(TokenStream& token_stream, ErrorList& error_list, CDFIncludeLoader include_loader)
	: mTokenStream(token_stream), mErrorList(error_list), mIncludeLoader(include_loader)
{
}

void Lexer::Analyze(StringView source, StringView file_name)
{
	const String* stored_name = mTokenStream.StoreFileName(file_name);

	mOpenFiles.PushBack(file_name);
	AnalyzeFile(source, stored_name);
	mOpenFiles.PopBack();
}

String Lexer::ResolveIncludePath(StringView including_file, StringView path)
{
	return ResolveRelativeToFile(including_file, path);
}

void Lexer::AnalyzeFile(StringView source, const String* file_name)
{
	Cursor cursor{source, 0, file_name};

	if (source.StartsWith(StringView("\xEF\xBB\xBF")))
	{
		cursor.Position = 3;
	}

	while (!cursor.AtEnd())
	{
		const char character = cursor.Peek();
		const size_t start_position = cursor.Position;

		if (IsWhitespaceCharacter(character))
		{
			cursor.Advance();
		}
		else if (character == '/' && cursor.Peek(1) == '/')
		{
			while (!cursor.AtEnd() && cursor.Peek() != '\n')
			{
				cursor.Advance();
			}
		}
		else if (character == '/' && cursor.Peek(1) == '*')
		{
			const SourceLocation start = cursor.Location();
			cursor.Advance();
			cursor.Advance();

			while (!cursor.AtEnd() && !(cursor.Peek() == '*' && cursor.Peek(1) == '/'))
			{
				cursor.Advance();
			}

			if (cursor.AtEnd())
			{
				mErrorList.AddError(start, "A block comment is never closed");
			}
			else
			{
				cursor.Advance();
				cursor.Advance();
			}
		}
		else if (character == '#')
		{
			ReadInclude(cursor);
		}
		else if (character == '"' || character == '\'')
		{
			Token token;
			(void)ReadString(cursor, token);
			PushToken(cursor, std::move(token));
		}
		else if (
			IsDigitCharacter(character) ||
			(character == '.' && IsDigitCharacter(cursor.Peek(1)) && !EndsPathPart(cursor.Previous())) ||
			(character == '-' &&
			 (IsDigitCharacter(cursor.Peek(1)) || (cursor.Peek(1) == '.' && IsDigitCharacter(cursor.Peek(2))))))
		{
			ReadNumber(cursor);
		}
		else if (IsIdentifierStart(character))
		{
			ReadIdentifier(cursor);
		}
		else if (const ETokenClass token_class = SingleCharClass(character); token_class != ETokenClass::Empty)
		{
			Token token;
			token.Class = token_class;
			token.Location = cursor.Location();
			token.Value = StringView(&character, 1);
			cursor.Advance();
			PushToken(cursor, std::move(token));
		}
		else
		{
			mErrorList.AddError(cursor.Location(), "Unexpected character '{}'", StringView(&character, 1));
			cursor.Advance();
		}

		CR_ASSERT(cursor.Position > start_position, "The lexer read no character");
	}
}

void Lexer::PushToken(Cursor& cursor, Token&& token)
{
	if (cursor.bFileStart)
	{
		mTokenStream.MarkFileStart();
		cursor.bFileStart = false;
	}

	mTokenStream.Push(std::move(token));
}

void Lexer::ReadNumber(Cursor& cursor)
{
	Token token;
	token.Class = ETokenClass::Integer;
	token.Location = cursor.Location();

	const size_t start = cursor.Position;
	const bool path_index = IsDigitCharacter(cursor.Peek()) && cursor.Previous() == '.';
	bool reported = false;
	bool bad_exponent = false;

	if (cursor.Peek() == '-')
	{
		cursor.Advance();
	}

	if (cursor.Peek() == '0' && (cursor.Peek(1) == 'x' || cursor.Peek(1) == 'X'))
	{
		cursor.Advance();
		cursor.Advance();

		if (!IsHexDigitCharacter(cursor.Peek()))
		{
			mErrorList.AddError(token.Location, "0x needs hex digits after it");
			reported = true;
		}

		while (IsHexDigitCharacter(cursor.Peek()))
		{
			cursor.Advance();
		}
	}
	else
	{
		while (IsDigitCharacter(cursor.Peek()))
		{
			cursor.Advance();
		}

		if (!path_index && cursor.Peek() == '.' && ContinuesFloat(cursor.Peek(1), cursor.Peek(2), cursor.Peek(3)))
		{
			token.Class = ETokenClass::Float;
			cursor.Advance();

			while (IsDigitCharacter(cursor.Peek()))
			{
				cursor.Advance();
			}
		}

		const char exponent_sign = cursor.Peek(1);

		if ((cursor.Peek() == 'e' || cursor.Peek() == 'E') &&
		    (IsDigitCharacter(exponent_sign) ||
		     ((exponent_sign == '+' || exponent_sign == '-') && IsDigitCharacter(cursor.Peek(2)))))
		{
			token.Class = ETokenClass::Float;
			cursor.Advance();
			cursor.Advance();

			while (IsDigitCharacter(cursor.Peek()))
			{
				cursor.Advance();
			}
		}
		else if (cursor.Peek() == 'e' || cursor.Peek() == 'E')
		{
			mErrorList.AddError(token.Location, "An exponent needs digits after it");
			reported = true;
			bad_exponent = true;
		}
	}

	token.Value = cursor.Source.Substring(start, cursor.Position - start);

	if (cursor.Peek() == 'f' && !IsIdentifierCharacter(cursor.Peek(1)))
	{
		token.Class = ETokenClass::Float;
		cursor.Advance();
	}
	else if (
		token.Class == ETokenClass::Integer &&
		(cursor.Peek() == 'u' || cursor.Peek() == 'i') &&
		!IsIdentifierCharacter(cursor.Peek(1)))
	{
		cursor.Advance();
	}

	const size_t junk_start = cursor.Position;

	if (bad_exponent)
	{
		cursor.Advance();

		if (cursor.Peek() == '+' || cursor.Peek() == '-')
		{
			cursor.Advance();
		}
	}

	while (IsIdentifierCharacter(cursor.Peek()))
	{
		cursor.Advance();
	}

	if (cursor.Position > junk_start && !reported)
	{
		mErrorList.AddError(
			token.Location,
			"Unexpected '{}' after the number {}",
			cursor.Source.Substring(junk_start, cursor.Position - junk_start),
			token.Value.View());
	}

	PushToken(cursor, std::move(token));
}

bool Lexer::ReadString(Cursor& cursor, Token& out_token)
{
	out_token.Class = ETokenClass::String;
	out_token.Location = cursor.Location();
	out_token.Value = String();

	const char quote = cursor.Advance();

	while (true)
	{
		if (cursor.AtEnd() || cursor.Peek() == '\n')
		{
			mErrorList.AddError(out_token.Location, "A string is never closed");
			return false;
		}

		const char character = cursor.Advance();

		if (character == quote)
		{
			return true;
		}

		if (character != '\\')
		{
			out_token.Value.Append(StringView(&character, 1));
			continue;
		}

		const SourceLocation escape_location = cursor.Location();
		const char escaped = cursor.AtEnd() ? '\0' : cursor.Advance();
		char replacement = escaped;

		switch (escaped)
		{
		case 't':
			replacement = '\t';
			break;
		case 'b':
			replacement = '\b';
			break;
		case 'n':
			replacement = '\n';
			break;
		case 'r':
			replacement = '\r';
			break;
		case 'f':
			replacement = '\f';
			break;
		case '\'':
		case '"':
		case '\\':
			break;
		default:
			mErrorList.AddError(escape_location, "Unknown escape sequence '\\{}'", StringView(&escaped, 1));
			continue;
		}

		out_token.Value.Append(StringView(&replacement, 1));
	}
}

void Lexer::ReadIdentifier(Cursor& cursor)
{
	Token token;
	token.Class = ETokenClass::Ident;
	token.Location = cursor.Location();

	const size_t start = cursor.Position;
	cursor.Advance();

	while (IsIdentifierCharacter(cursor.Peek()))
	{
		cursor.Advance();
	}

	token.Value = cursor.Source.Substring(start, cursor.Position - start);
	PushToken(cursor, std::move(token));
}

void Lexer::ReadInclude(Cursor& cursor)
{
	const SourceLocation location = cursor.Location();
	cursor.Advance();

	const size_t start = cursor.Position;

	while (IsIdentifierCharacter(cursor.Peek()))
	{
		cursor.Advance();
	}

	const StringView directive = cursor.Source.Substring(start, cursor.Position - start);

	if (directive != StringView("include"))
	{
		mErrorList.AddError(location, "Unknown directive '#{}'", directive);
		return;
	}

	while (cursor.Peek() == ' ' || cursor.Peek() == '\t')
	{
		cursor.Advance();
	}

	if (cursor.Peek() != '"')
	{
		mErrorList.AddError(location, "#include needs a quoted path");
		return;
	}

	Token path;

	if (!ReadString(cursor, path))
	{
		return;
	}

	String path_text = path.Value;
	const String slashed = NormalizeSlashes(path_text.View());

	if (StemOf(slashed.View()).Size() == FileNameOf(slashed.View()).Size())
	{
		path_text.Append(StringView(".cdf"));
	}

	const String resolved = ResolveIncludePath(location.GetFileName(), path_text.View());

	if (mOpenFiles.Contains(resolved))
	{
		mErrorList.AddError(location, "\"{}\" includes itself", resolved.View());
		return;
	}

	if (mOpenFiles.Size() >= kMaxIncludeDepth)
	{
		mErrorList.AddError(location, "Includes nest more than {} deep at \"{}\"", kMaxIncludeDepth, resolved.View());
		return;
	}

	if (!mIncludeLoader)
	{
		mErrorList.AddError(location, "Can't include \"{}\" with no include loader", resolved.View());
		return;
	}

	if (mIncludeCount >= kMaxIncludes)
	{
		if (mIncludeCount == kMaxIncludes)
		{
			mErrorList.AddError(location, "The document includes more than {} files", kMaxIncludes);
			++mIncludeCount;
		}

		return;
	}

	++mIncludeCount;

	const Optional<String> text = mIncludeLoader(resolved.View());

	if (!text.HasValue())
	{
		mErrorList.AddError(location, "Can't open included file \"{}\"", resolved.View());
		return;
	}

	if (text->Size() > kMaxIncludedBytes - mIncludedBytes)
	{
		if (!mbIncludedBytesReported)
		{
			mErrorList.AddError(location, "The document's includes add up to more than {} bytes", kMaxIncludedBytes);
			mbIncludedBytesReported = true;
		}

		return;
	}

	mIncludedBytes += text->Size();
	Analyze(text->View(), resolved.View());
}

} // namespace CR
