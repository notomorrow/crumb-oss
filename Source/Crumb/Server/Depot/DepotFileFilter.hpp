// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Depot/WorkspaceView.hpp>

namespace CR {





struct DepotFileFilter
{
	const WorkspaceView* pView = nullptr;
	Span<const PathPattern> Patterns;
};

} // namespace CR
