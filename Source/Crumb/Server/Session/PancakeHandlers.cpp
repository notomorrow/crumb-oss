// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Utf8.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/PancakeMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerPermissions.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr StringView kWholeStream = "...";

StackRecord MakeStackRecord(const DepotStack& stack)
{
	StackRecord record;
	record.Name = stack.Name;
	record.Stream = stack.StreamRoot;
	record.CreateTime = stack.CreatedTime;
	record.TopVersion = stack.TopVersion;
	record.TopChange = stack.TopChange;

	return record;
}

PancakeRecord MakePancakeRecord(const DepotStack& stack, const DepotPancake& pancake, uint32 notes_limit = 0)
{
	PancakeRecord record;
	record.Stack = stack.Name;
	record.Stream = stack.StreamRoot;
	record.Number = pancake.Number;
	record.Version = pancake.Version;
	record.Change = pancake.Change;
	record.UserName = pancake.UserName;
	record.Time = pancake.Time;
	record.bWithdrawn = pancake.bWithdrawn;
	const size_t limit = notes_limit == 0 ? kMaxWireTextSize : std::min<size_t>(notes_limit, kMaxWireTextSize);
	record.Notes = TruncateUtf8(pancake.Notes.View(), limit);

	return record;
}

DepotResult<DepotStack> RequireStack(const ServerSession& session, StringView name, EPathAccess access)
{
	CR_TRY_ASSIGN(DepotStack stack, session.GetDepot().FindStack(name));
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	if (!permissions.MayList(stack.StreamRoot.View(), kWholeStream))
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no stack {}", name);
	}

	CR_TRY(permissions.Check(stack.StreamRoot.View(), kWholeStream, access));

	return stack;
}

} // namespace

DepotResult<> HandleCreateStack(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const CreateStackRequest create, DecodeRequest<CreateStackRequest>(session, request));
	CR_TRY(CheckPathAccess(session, create.Stream.View(), kWholeStream, EPathAccess::Write));

	Depot& depot = session.GetDepot();
	DepotResult<DepotStack> created = depot.CreateStack(session.GetUser(), create.Name.View(), create.Stream.View());
	CreateStackResponse response;

	if (created.has_value())
	{
		response.Stack = MakeStackRecord(*created);
		response.bCreated = true;

		return SendResponse(session, request, response);
	}

	if (created.error().Code() != EErrorCode::AlreadyExists)
	{
		return std::move(created.error());
	}

	CR_TRY_ASSIGN(const DepotStack existing, depot.FindStack(create.Name.View()));

	if (FoldPathCase(existing.StreamRoot.View()) != FoldPathCase(create.Stream.View()))
	{
		return std::move(created.error());
	}

	response.Stack = MakeStackRecord(existing);

	return SendResponse(session, request, response);
}

DepotResult<> HandleListStacks(ServerSession& session, const Frame& request)
{
	CR_TRY(DecodeRequest<ListStacksRequest>(session, request));
	CR_TRY_ASSIGN(const Array<DepotStack> stacks, session.GetDepot().ListStacks());
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	ListStacksResponse response;

	for (const DepotStack& stack : stacks)
	{
		if (!permissions.MayList(stack.StreamRoot.View(), kWholeStream))
		{
			continue;
		}

		if (response.Stacks.Size() == kMaxStackRecordsPerFrame)
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Stacks.Clear();
		}

		response.Stacks.PushBack(MakeStackRecord(stack));
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandlePublishPancake(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const PublishPancakeRequest publish, DecodeRequest<PublishPancakeRequest>(session, request));
	CR_TRY_ASSIGN(const DepotStack stack, RequireStack(session, publish.Stack.View(), EPathAccess::Write));
	CR_TRY_ASSIGN(
		const DepotPublishedPancake published,
		session.GetDepot().PublishPancake(
			session.GetUser(),
			stack.Id,
			publish.Version.View(),
			publish.Change,
			publish.Notes.View()));

	PublishPancakeResponse response;
	response.Pancake = MakePancakeRecord(stack, published.Pancake);
	response.bPublished = published.bPublished;

	return SendResponse(session, request, response);
}

DepotResult<> HandleListPancakes(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ListPancakesRequest list, DecodeRequest<ListPancakesRequest>(session, request));
	CR_TRY_ASSIGN(const DepotStack stack, RequireStack(session, list.Stack.View(), EPathAccess::Read));
	ListPancakesResponse response;
	Optional<uint32> before;
	uint64 listed = 0;

	while (true)
	{
		const uint64 wanted = list.MaxPancakes == 0 ? kMaxPancakeRecordsPerFrame : list.MaxPancakes - listed;
		const uint32 count = static_cast<uint32>(std::min<uint64>(wanted, kMaxPancakeRecordsPerFrame));

		if (count == 0)
		{
			break;
		}

		CR_TRY_ASSIGN(
			const Array<DepotPancake> pancakes,
			session.GetDepot().ListPancakes(stack.Id, count, before, list.bIncludeWithdrawn));

		if (!pancakes.IsEmpty() && !response.Pancakes.IsEmpty())
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Pancakes.Clear();
		}

		for (const DepotPancake& pancake : pancakes)
		{
			response.Pancakes.PushBack(MakePancakeRecord(stack, pancake, list.NotesLimit));
		}

		listed += pancakes.Size();

		if (pancakes.Size() < count)
		{
			break;
		}

		before = pancakes.Back().Number;
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleGetPancake(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const GetPancakeRequest get, DecodeRequest<GetPancakeRequest>(session, request));
	CR_TRY_ASSIGN(const DepotStack stack, RequireStack(session, get.Stack.View(), EPathAccess::Read));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(
		const DepotPancake pancake,
		get.Version.IsEmpty() ? depot.GetTopPancake(stack.Id) : depot.GetPancake(stack.Id, get.Version.View()));

	GetPancakeResponse response;
	response.Pancake = MakePancakeRecord(stack, pancake);

	return SendResponse(session, request, response);
}

DepotResult<> HandleWithdrawPancake(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const WithdrawPancakeRequest withdraw, DecodeRequest<WithdrawPancakeRequest>(session, request));
	CR_TRY_ASSIGN(const DepotStack stack, RequireStack(session, withdraw.Stack.View(), EPathAccess::Write));
	CR_TRY_ASSIGN(
		const DepotPancake pancake,
		session.GetDepot().SetPancakeWithdrawn(stack.Id, withdraw.Version.View(), withdraw.bWithdrawn));

	WithdrawPancakeResponse response;
	response.Pancake = MakePancakeRecord(stack, pancake);

	return SendResponse(session, request, response);
}

} // namespace CR
