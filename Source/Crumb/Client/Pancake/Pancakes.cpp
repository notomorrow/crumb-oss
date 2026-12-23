// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Pancake/Pancakes.hpp>

#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Pancake/PancakeRecipe.hpp>
#include <Crumb/Client/ServerInfo.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>

#include <utility>

namespace CR {

ClientResult<CreateStackResult> CreateStack(Connection& connection, StringView name, StringView stream)
{
	CreateStackRequest request;
	request.Name = name;
	request.Stream = stream;
	CR_TRY_ASSIGN(CreateStackResponse response, connection.Request<CreateStackResponse>(request));

	CreateStackResult result;
	result.Stack = std::move(response.Stack);
	result.bCreated = response.bCreated;

	return result;
}

ClientResult<Array<StackRecord>> ListStacks(Connection& connection)
{
	Array<StackRecord> stacks;
	CR_TRY(connection.RequestStream<ListStacksResponse>(ListStacksRequest{}, [&](ListStacksResponse&& frame) -> Result<> {
		for (StackRecord& stack : frame.Stacks)
		{
			stacks.PushBack(std::move(stack));
		}

		return {};
	}));

	return stacks;
}

ClientResult<PublishPancakeResult> PublishPancake(Connection& connection, const PublishPancakeOptions& options)
{
	PublishPancakeRequest request;
	request.Stack = options.Stack;
	request.Version = options.Version;
	request.Change = options.Change;
	request.Notes = options.Notes;

	if (options.Change == kHeadChange)
	{
		CR_TRY_ASSIGN(const ServerInfo info, GetServerInfo(connection));
		request.Change = info.LatestChange;
	}

	CR_TRY_ASSIGN(PublishPancakeResponse response, connection.Request<PublishPancakeResponse>(request));

	PublishPancakeResult result;
	result.Pancake = std::move(response.Pancake);
	result.bPublished = response.bPublished;

	return result;
}

ClientResult<bool> HasPancakeRecipe(Connection& connection, StringView stream, ChangeId change)
{
	ListFilesRequest request;
	request.Stream = stream;
	request.Change = change;
	request.Patterns.PushBack(String(PancakeRecipe::kFileName));
	bool found = false;
	CR_TRY(connection.RequestStream<ListFilesResponse>(request, [&](ListFilesResponse&& frame) -> Result<> {
		found = found || !frame.Files.IsEmpty();

		return {};
	}));

	return found;
}

ClientResult<Array<PancakeRecord>> ListPancakes(Connection& connection, const ListPancakesOptions& options)
{
	ListPancakesRequest request;
	request.Stack = options.Stack;
	request.MaxPancakes = options.MaxPancakes;
	request.NotesLimit = options.NotesLimit;
	request.bIncludeWithdrawn = options.bIncludeWithdrawn;

	Array<PancakeRecord> pancakes;
	CR_TRY(connection.RequestStream<ListPancakesResponse>(request, [&](ListPancakesResponse&& frame) -> Result<> {
		for (PancakeRecord& pancake : frame.Pancakes)
		{
			pancakes.PushBack(std::move(pancake));
		}

		return {};
	}));

	return pancakes;
}

ClientResult<PancakeRecord> GetPancake(Connection& connection, StringView stack, StringView version)
{
	GetPancakeRequest request;
	request.Stack = stack;
	request.Version = version;
	CR_TRY_ASSIGN(GetPancakeResponse response, connection.Request<GetPancakeResponse>(request));

	return std::move(response.Pancake);
}

ClientResult<PancakeRecord> WithdrawPancake(
	Connection& connection,
	StringView stack,
	StringView version,
	bool withdrawn)
{
	WithdrawPancakeRequest request;
	request.Stack = stack;
	request.Version = version;
	request.bWithdrawn = withdrawn;
	CR_TRY_ASSIGN(WithdrawPancakeResponse response, connection.Request<WithdrawPancakeResponse>(request));

	return std::move(response.Pancake);
}

ClientResult<PancakeUpdate> CheckForPancakeUpdate(Connection& connection, StringView stack, StringView have_version)
{
	PancakeUpdate update;
	CR_TRY_ASSIGN(update.Top, GetPancake(connection, stack));
	update.bAvailable = !EqualsIgnoreAsciiCase(update.Top.Version.View(), have_version);

	return update;
}

} // namespace CR
