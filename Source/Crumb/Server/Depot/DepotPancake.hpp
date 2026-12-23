// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

struct DepotStack
{
	StackId Id = {};
	String Name;
	StreamId Stream = {};
	String StreamRoot;
	uint64 CreatedTime = 0;
	String TopVersion;
	ChangeId TopChange = {};
};

struct DepotPancake
{
	uint32 Number = 0;
	String Version;
	ChangeId Change = {};
	UserId User = {};
	String UserName;
	uint64 Time = 0;
	bool bWithdrawn = false;
	String Notes;
};

struct DepotPublishedPancake
{
	DepotPancake Pancake;
	bool bPublished = false;
};

} // namespace CR
