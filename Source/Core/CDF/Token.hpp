// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>

namespace CR {

struct SourceLocation
{
	const String* pFileName = nullptr;
	int32 Line = 0;
	int32 Column = 0;

	CR_FORCEINLINE StringView GetFileName() const
	{
		if (pFileName == nullptr)
		{
			return StringView();
		}

		return pFileName->View();
	}
};

CR_DECLARE_ENUM_TYPED(
	ETokenClass,
	uint8,
	Empty,
	Integer,
	Float,
	String,
	Ident,
	Comma,
	Semicolon,
	Colon,
	Dot,
	Equals,
	Pipe,
	Minus,
	OpenParenth,
	CloseParenth,
	OpenBracket,
	CloseBracket,
	OpenBrace,
	CloseBrace);

struct Token
{
	ETokenClass Class = ETokenClass::Empty;
	String Value;
	SourceLocation Location;

	CR_FORCEINLINE bool Is(ETokenClass token_class) const
	{
		return Class == token_class;
	}

	CR_FORCEINLINE bool IsIdent(StringView text) const
	{
		return Class == ETokenClass::Ident && Value.View() == text;
	}
};

class TokenStream
{
public:
	CR_FORCEINLINE void Push(Token&& token)
	{
		mEndToken.Location = token.Location;
		mTokens.PushBack(std::move(token));
	}

	CR_FORCEINLINE bool HasNext() const
	{
		return mPosition < mTokens.Size();
	}

	const Token& Peek(size_t offset = 0) const;

	const Token& Next();

	const Token& Previous() const;

	CR_FORCEINLINE size_t GetPosition() const
	{
		return mPosition;
	}

	CR_FORCEINLINE void SetPosition(size_t position)
	{
		mPosition = position;
	}

	CR_FORCEINLINE size_t Size() const
	{
		return mTokens.Size();
	}

	const String* StoreFileName(StringView file_name);

	CR_FORCEINLINE void MarkFileStart()
	{
		mFileStarts.PushBack(mTokens.Size());
	}

	CR_FORCEINLINE bool IsFileStart() const
	{
		return mFileStarts.Contains(mPosition);
	}

private:
	Array<Token> mTokens;
	Array<UniquePtr<String>> mFileNames;
	Array<size_t> mFileStarts;
	Token mEndToken;
	size_t mPosition = 0;
};

} // namespace CR
