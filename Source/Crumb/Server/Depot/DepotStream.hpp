// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(EStreamState, uint8, Open = 0, Closed = 1);

struct DepotRecord
{
	DepotId Id = {};
	String Name;
	StreamId MainStream = {};
	uint64 CreatedTime = 0;
};

struct DepotStream
{
	StreamId Id = {};
	DepotId Depot = {};
	String Root;
	String Name;
	StreamId Parent = {};
	ChangeId CreatedChange = {};
	EStreamState State = EStreamState::Open;
};

struct DepotCreatedStream
{
	DepotStream Stream;
	ChangeId Change = {};
	uint64 FileCount = 0;
};

} // namespace CR
