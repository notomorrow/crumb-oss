// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/MessageTestHelpers.hpp>

#include <Crumb/Common/Protocol/PancakeMessages.hpp>

using namespace CR;
using namespace CR::Test;

namespace {

StackRecord MakeStack()
{
	StackRecord stack;
	stack.Name = "beans";
	stack.Stream = "//beans/Main";
	stack.CreateTime = 1'781'186'400;
	stack.TopVersion = "1.4.0";
	stack.TopChange = ChangeId(1180);

	return stack;
}

PancakeRecord MakePancake()
{
	PancakeRecord pancake;
	pancake.Stack = "beans";
	pancake.Stream = "//beans/Main";
	pancake.Number = 7;
	pancake.Version = "1.4.0";
	pancake.Change = ChangeId(1180);
	pancake.UserName = "sam";
	pancake.Time = 1'781'186'400;
	pancake.bWithdrawn = true;
	pancake.Notes = "Faster start\n\nAnd fewer crashes";

	return pancake;
}

} // namespace

TEST_CASE("Stack messages round trip and refuse cuts, trailing bytes and bad names")
{
	CreateStackRequest create;
	create.Name = "beans";
	create.Stream = "//beans/Main";
	CHECK(RoundTrips(create));
	CHECK(RejectsCutsAndTrailing(create));

	create.Name = "be/ans";
	CHECK(IsRefused(create));
	create.Name = "beans";
	create.Stream = "beans";
	CHECK(IsRefused(create));

	CreateStackResponse created;
	created.Stack = MakeStack();
	created.bCreated = true;
	CHECK(RoundTrips(created));
	CHECK(RejectsCutsAndTrailing(created));

	CHECK(RoundTrips(ListStacksRequest{}));
	CHECK(RejectsCutsAndTrailing(ListStacksRequest{}));

	ListStacksResponse listed;
	listed.Stacks.PushBack(MakeStack());
	listed.Stacks.PushBack(MakeStack());
	listed.Stacks[1].TopVersion = "";
	listed.Stacks[1].TopChange = ChangeId(0);
	CHECK(RoundTrips(listed));
	CHECK(RejectsCutsAndTrailing(listed));
}

TEST_CASE("Pancake messages round trip and refuse cuts, trailing bytes and bad versions")
{
	PublishPancakeRequest publish;
	publish.Stack = "beans";
	publish.Version = "1.4.0";
	publish.Change = ChangeId(1180);
	publish.Notes = "Faster start";
	CHECK(RoundTrips(publish));
	CHECK(RejectsCutsAndTrailing(publish));

	publish.Version = "";
	CHECK(IsRefused(publish));
	publish.Version = "1.4 0";
	CHECK(IsRefused(publish));
	publish.Version = "1.4.0";
	publish.Notes = MakeText(kMaxWireTextSize + 1);
	CHECK(IsRefused(publish));

	PublishPancakeResponse published;
	published.Pancake = MakePancake();
	published.bPublished = true;
	CHECK(RoundTrips(published));
	CHECK(RejectsCutsAndTrailing(published));

	ListPancakesRequest list;
	list.Stack = "beans";
	list.MaxPancakes = 5;
	list.NotesLimit = 80;
	list.bIncludeWithdrawn = true;
	CHECK(RoundTrips(list));
	CHECK(RejectsCutsAndTrailing(list));

	ListPancakesResponse listed;
	listed.Pancakes.PushBack(MakePancake());
	CHECK(RoundTrips(listed));
	CHECK(RejectsCutsAndTrailing(listed));

	GetPancakeRequest get;
	get.Stack = "beans";
	CHECK(RoundTrips(get));
	get.Version = "1.4.0";
	CHECK(RoundTrips(get));
	CHECK(RejectsCutsAndTrailing(get));

	GetPancakeResponse got;
	got.Pancake = MakePancake();
	CHECK(RoundTrips(got));
	CHECK(RejectsCutsAndTrailing(got));

	WithdrawPancakeRequest withdraw;
	withdraw.Stack = "beans";
	CHECK(IsRefused(withdraw));
	withdraw.Version = "1.4.0";
	CHECK(RoundTrips(withdraw));
	CHECK(RejectsCutsAndTrailing(withdraw));

	WithdrawPancakeResponse withdrawn;
	withdrawn.Pancake = MakePancake();
	CHECK(RoundTrips(withdrawn));
	CHECK(RejectsCutsAndTrailing(withdrawn));
}
