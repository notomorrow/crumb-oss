// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Error.hpp>
#include <Core/Format.hpp>
#include <Core/Macros.hpp>
#include <Core/Result.hpp>
#include <Crumb/Common/Protocol/ErrorCode.hpp>
#include <Crumb/Server/Depot/DepotLock.hpp>

#include <source_location>
#include <utility>

namespace CR {

class DepotError : public Error
{
public:
	DepotError() = default;

	DepotError(EErrorCode code, String message, std::source_location location = std::source_location::current())
		: Error(std::move(message), location), mCode(code)
	{
	}

	DepotError(Error error) : Error(std::move(error)), mCode(EErrorCode::Internal) {}

	CR_FORCEINLINE EErrorCode Code() const
	{
		return mCode;
	}

	CR_FORCEINLINE const Array<String>& Paths() const
	{
		return mPaths;
	}

	DepotError&& WithPaths(Array<String> paths) &&
	{
		mPaths = std::move(paths);

		return std::move(*this);
	}

	CR_FORCEINLINE const Array<DepotLockHolder>& LockHolders() const
	{
		return mLockHolders;
	}

	DepotError&& WithLockHolders(Array<DepotLockHolder> holders) &&
	{
		mLockHolders = std::move(holders);

		return std::move(*this);
	}

private:
	EErrorCode mCode = EErrorCode::Internal;
	Array<String> mPaths;
	Array<DepotLockHolder> mLockHolders;
};

template <typename T = void>
using DepotResult = Result<T, DepotError>;

} // namespace CR

#define CR_MAKE_DEPOT_ERROR(code, format, ...) \
	::CR::DepotError(::CR::EErrorCode::code, ::CR::Format(format __VA_OPT__(, ) __VA_ARGS__))
