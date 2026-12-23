// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Error.hpp>
#include <Crumb/Common/Protocol/ErrorCode.hpp>

#include <source_location>
#include <utility>

namespace CR {

class RemoteError : public Error
{
public:
	RemoteError() = default;

	RemoteError(
		EErrorCode code,
		String message,
		std::source_location location = std::source_location::current())
		: Error(std::move(message), location), mCode(code)
	{
	}

	RemoteError(Error error) : Error(std::move(error)) {}

	CR_FORCEINLINE EErrorCode Code() const
	{
		return mCode;
	}

	CR_FORCEINLINE bool IsFromServer() const
	{
		return mCode != EErrorCode::None;
	}

	CR_FORCEINLINE const Array<String>& Paths() const
	{
		return mPaths;
	}

	RemoteError&& WithPaths(Array<String> paths) &&
	{
		mPaths = std::move(paths);

		return std::move(*this);
	}

private:
	EErrorCode mCode = EErrorCode::None;
	Array<String> mPaths;
};

} // namespace CR
