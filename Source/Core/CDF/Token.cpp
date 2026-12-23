// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/CDF/Token.hpp>

namespace CR {

const Token& TokenStream::Peek(size_t offset) const
{
	const size_t index = mPosition + offset;

	if (index >= mTokens.Size())
	{
		return mEndToken;
	}

	return mTokens[index];
}

const Token& TokenStream::Next()
{
	const Token& token = Peek();

	if (mPosition < mTokens.Size())
	{
		++mPosition;
	}

	return token;
}

const Token& TokenStream::Previous() const
{
	if (mPosition == 0)
	{
		return Peek();
	}

	return mTokens[mPosition - 1];
}

const String* TokenStream::StoreFileName(StringView file_name)
{
	for (const UniquePtr<String>& stored : mFileNames)
	{
		if (stored->View() == file_name)
		{
			return stored.Get();
		}
	}

	return mFileNames.PushBack(MakeUnique<String>(file_name)).Get();
}

} // namespace CR
