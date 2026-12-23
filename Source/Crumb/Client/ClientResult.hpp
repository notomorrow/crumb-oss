// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Result.hpp>
#include <Crumb/Common/Protocol/RemoteError.hpp>

namespace CR {

template <typename T = void>
using ClientResult = Result<T, RemoteError>;

CR_FORCEINLINE bool HasErrorCode(const RemoteError& error, EErrorCode code)
{
	return error.Code() == code;
}

} // namespace CR
