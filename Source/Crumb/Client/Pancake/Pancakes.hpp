// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/PancakeMessages.hpp>

namespace CR {

class Connection;

struct CreateStackResult
{
	StackRecord Stack;
	bool bCreated = false;
};

ClientResult<CreateStackResult> CreateStack(Connection& connection, StringView name, StringView stream);

ClientResult<Array<StackRecord>> ListStacks(Connection& connection);

struct PublishPancakeOptions
{
	String Stack;
	String Version;
	ChangeId Change = kHeadChange;
	String Notes;
};

struct PublishPancakeResult
{
	PancakeRecord Pancake;
	bool bPublished = false;
};

ClientResult<PublishPancakeResult> PublishPancake(Connection& connection, const PublishPancakeOptions& options);

ClientResult<bool> HasPancakeRecipe(Connection& connection, StringView stream, ChangeId change);

struct ListPancakesOptions
{
	String Stack;
	uint32 MaxPancakes = 0;
	uint32 NotesLimit = 0;
	bool bIncludeWithdrawn = false;
};

ClientResult<Array<PancakeRecord>> ListPancakes(Connection& connection, const ListPancakesOptions& options);

ClientResult<PancakeRecord> GetPancake(Connection& connection, StringView stack, StringView version = {});

ClientResult<PancakeRecord> WithdrawPancake(
	Connection& connection,
	StringView stack,
	StringView version,
	bool withdrawn = true);

struct PancakeUpdate
{
	PancakeRecord Top;
	bool bAvailable = false;
};

ClientResult<PancakeUpdate> CheckForPancakeUpdate(Connection& connection, StringView stack, StringView have_version);

} // namespace CR
