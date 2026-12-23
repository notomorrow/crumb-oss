// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/CDF/Token.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Format.hpp>
#include <Core/Reflection/Enum.hpp>

#include <utility>

namespace CR {

CR_DECLARE_ENUM_TYPED(EErrorLevel, uint8, Error, Warning);

struct CompilerError
{
	EErrorLevel Level = EErrorLevel::Error;
	String Message;
	String FileName;
	int32 Line = 0;
	int32 Column = 0;

	String ToString() const;
};

class ErrorList
{
public:
	static constexpr size_t kMaxErrors = 1000;

	template <typename... Args>
	void Add(EErrorLevel level, const SourceLocation& location, std::format_string<Args...> format, Args&&... args)
	{
		Insert(
			CompilerError{
				level,
				Format(format, std::forward<Args>(args)...),
				location.GetFileName(),
				location.Line,
				location.Column});
	}

	template <typename... Args>
	void AddError(const SourceLocation& location, std::format_string<Args...> format, Args&&... args)
	{
		Add(EErrorLevel::Error, location, format, std::forward<Args>(args)...);
	}

	template <typename... Args>
	void AddWarning(const SourceLocation& location, std::format_string<Args...> format, Args&&... args)
	{
		Add(EErrorLevel::Warning, location, format, std::forward<Args>(args)...);
	}

	CR_FORCEINLINE bool HasErrors() const
	{
		return mbHasErrors;
	}

	CR_FORCEINLINE Span<const CompilerError> GetErrors() const
	{
		return Span<const CompilerError>(mErrors.Data(), mErrors.Size());
	}

	CR_FORCEINLINE size_t Size() const
	{
		return mErrors.Size();
	}

	String ToString() const;

private:
	void Insert(CompilerError&& error);
	void AddTooManyErrorsWarning(const CompilerError& error);
	bool Contains(const CompilerError& error) const;

	Array<CompilerError> mErrors;
	HashMap<uint64, uint32> mFirstWithHash;
	bool mbHasErrors = false;
	bool mbDropped = false;
};

} // namespace CR
