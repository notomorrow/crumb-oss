// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/CDF/CompilerError.hpp>

#include <Core/Hash.hpp>

namespace CR {

namespace {

uint64 HashError(const CompilerError& error)
{
	uint64 hash = HashChars(error.Message);
	hash = HashCombine(hash, HashChars(error.FileName));
	hash = HashCombine(hash, static_cast<uint64>(error.Level));
	hash = HashCombine(hash, static_cast<uint64>(static_cast<uint32>(error.Line)));

	return HashCombine(hash, static_cast<uint64>(static_cast<uint32>(error.Column)));
}

bool IsSameError(const CompilerError& first, const CompilerError& second)
{
	return first.Level == second.Level &&
	       first.Line == second.Line &&
	       first.Column == second.Column &&
	       first.Message.View() == second.Message.View() &&
	       first.FileName.View() == second.FileName.View();
}

} // namespace

String CompilerError::ToString() const
{
	const StringView level = Level == EErrorLevel::Error ? StringView("error") : StringView("warning");
	return Format("{}:{}:{}: {}: {}", FileName, Line, Column, level, Message);
}

void ErrorList::Insert(CompilerError&& error)
{
	const uint64 hash = HashError(error);
	const auto first = mFirstWithHash.Find(hash);
	const bool hash_seen = first != mFirstWithHash.end();

	if (hash_seen && (IsSameError(mErrors[first->Value], error) || Contains(error)))
	{
		return;
	}

	if (mErrors.Size() >= kMaxErrors)
	{
		AddTooManyErrorsWarning(error);
		return;
	}

	if (!hash_seen)
	{
		mFirstWithHash.Insert(hash, static_cast<uint32>(mErrors.Size()));
	}

	mbHasErrors |= error.Level == EErrorLevel::Error;
	mErrors.PushBack(std::move(error));
}

void ErrorList::AddTooManyErrorsWarning(const CompilerError& error)
{
	mbHasErrors |= error.Level == EErrorLevel::Error;

	if (mbDropped)
	{
		return;
	}

	mbDropped = true;
	mErrors.PushBack(
		CompilerError{
			EErrorLevel::Warning,
			Format("There are more than {} problems, so the rest aren't listed", kMaxErrors),
			error.FileName,
			error.Line,
			error.Column});
}

bool ErrorList::Contains(const CompilerError& error) const
{
	for (const CompilerError& existing : mErrors)
	{
		if (IsSameError(existing, error))
		{
			return true;
		}
	}

	return false;
}

String ErrorList::ToString() const
{
	String text;

	for (const CompilerError& error : mErrors)
	{
		text.Append(error.ToString().View());
		text.Append(StringView("\n"));
	}

	return text;
}

} // namespace CR
