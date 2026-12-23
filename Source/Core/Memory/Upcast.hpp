// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Macros.hpp>

namespace CR {

template <typename T, typename U>
CR_FORCEINLINE T* UpcastObject(U* object)
{
	T* base = object;

	if (static_cast<const void*>(base) != static_cast<const void*>(object)) [[unlikely]]
	{
		AssertFailed(
			"UpcastObject",
			__FILE__,
			__LINE__,
			"A pointer only converts to a base that starts at the object's address");
	}

	return base;
}

} // namespace CR
