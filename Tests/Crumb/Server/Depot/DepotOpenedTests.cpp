// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "DepotTestSupport.hpp"

using namespace CR;

namespace {

Array<DepotAddFile> MakeAdds(std::initializer_list<const char*> paths)
{
	Array<DepotAddFile> adds;

	for (const char* path : paths)
	{
		adds.PushBack(DepotAddFile{path, FileType::Default(EFileTypeBase::Text)});
	}

	return adds;
}

DepotResult<Array<DepotOpenedFile>> OpenAdds(
	Depot& depot,
	WorkspaceId workspace,
	UserId user,
	std::initializer_list<const char*> paths)
{
	const Array<DepotAddFile> adds = MakeAdds(paths);

	return depot.OpenForAdd(workspace, user, adds);
}

String ListOpened(Depot& depot, WorkspaceId workspace)
{
	String text;
	DepotResult<> listed = depot.ForEachOpened(workspace, [&](const DepotOpenedFile& file) -> Result<> {
		if (!text.IsEmpty())
		{
			text.Append(' ');
		}

		text.Append(file.Path.View());

		return {};
	});

	return listed.has_value() ? text : String(listed.error().Message());
}

} // namespace

TEST_CASE("Depot: files open for add once, idempotently, and revert by pattern")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const Array<DepotAddFile> adds = MakeAdds({"Source/Main.cpp", "Content/Hero.level", "Readme.md"});
	DepotResult<Array<DepotOpenedFile>> opened = depot.OpenForAdd(fixture.Workspace, fixture.Admin, adds);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Size() == 3);
	CHECK((*opened)[0].Action == EFileAction::Add);
	CHECK((*opened)[0].BaseChange == ChangeId{});
	CHECK((*opened)[0].Change == Depot::kDefaultPendingChange);
	CHECK(ListOpened(depot, fixture.Workspace) == "Content/Hero.level Readme.md Source/Main.cpp");

	Array<DepotAddFile> retyped = MakeAdds({"Readme.md"});
	retyped[0].Type = FileType::Default(EFileTypeBase::Binary);
	DepotResult<Array<DepotOpenedFile>> again = depot.OpenForAdd(fixture.Workspace, fixture.Admin, retyped);
	REQUIRE(again.has_value());
	CHECK(again->IsEmpty());
	DepotOpenedFile readme;
	REQUIRE(depot
	            .ForEachOpened(
					fixture.Workspace,
					[&](const DepotOpenedFile& file) -> Result<> {
						if (file.Path == "Readme.md")
						{
							readme = file;
						}

						return {};
					})
	            .has_value());
	CHECK(readme.Type == FileType::Default(EFileTypeBase::Binary));

	DepotResult<Array<DepotOpenedFile>> case_clash = OpenAdds(depot, fixture.Workspace, fixture.Admin, {"README.md"});
	REQUIRE_FALSE(case_clash.has_value());
	CHECK(case_clash.error().Code() == EErrorCode::AlreadyExists);
	REQUIRE(case_clash.error().Paths().Size() == 1);
	CHECK(case_clash.error().Paths()[0] == "README.md");

	DepotResult<Array<DepotOpenedFile>> in_request = OpenAdds(depot, fixture.Workspace, fixture.Admin, {"Docs/A.txt", "docs/a.TXT"});
	REQUIRE_FALSE(in_request.has_value());
	CHECK(in_request.error().Code() == EErrorCode::AlreadyExists);
	CHECK(ListOpened(depot, fixture.Workspace) == "Content/Hero.level Readme.md Source/Main.cpp");

	DepotResult<Array<DepotOpenedFile>> below_file = OpenAdds(depot, fixture.Workspace, fixture.Admin, {"readme.md/Notes.txt"});
	REQUIRE_FALSE(below_file.has_value());
	CHECK(below_file.error().Code() == EErrorCode::AlreadyExists);

	DepotResult<Array<DepotOpenedFile>> is_folder = OpenAdds(depot, fixture.Workspace, fixture.Admin, {"SOURCE"});
	REQUIRE_FALSE(is_folder.has_value());
	CHECK(is_folder.error().Code() == EErrorCode::AlreadyExists);

	for (const char* bad : {"", "../x", "a//b", "con.txt", "a/b.", "x#1", "/abs"})
	{
		DepotResult<Array<DepotOpenedFile>> refused = OpenAdds(depot, fixture.Workspace, fixture.Admin, {bad});
		REQUIRE_FALSE(refused.has_value());
		CHECK_MESSAGE(refused.error().Code() == EErrorCode::InvalidArgument, bad);
	}

	DepotResult<UserId> bob = depot.CreateUser("bob", "");
	REQUIRE(bob.has_value());
	CHECK(OpenAdds(depot, fixture.Workspace, *bob, {"x.txt"}).error().Code() == EErrorCode::PermissionDenied);
	CHECK(OpenAdds(depot, WorkspaceId{99}, fixture.Admin, {"x.txt"}).error().Code() == EErrorCode::NotFound);

	const PathPattern pattern = *PathPattern::Parse("source/...");
	DepotResult<Array<DepotOpenedFile>> reverted = depot.RevertFiles(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&pattern, 1));
	REQUIRE(reverted.has_value());
	REQUIRE(reverted->Size() == 1);
	CHECK((*reverted)[0].Path == "Source/Main.cpp");
	CHECK(ListOpened(depot, fixture.Workspace) == "Content/Hero.level Readme.md");

	DepotResult<Array<DepotOpenedFile>> none = depot.RevertFiles(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&pattern, 1));
	REQUIRE(none.has_value());
	CHECK(none->IsEmpty());
}

TEST_CASE("Depot: a path at head can't be added again, in any case, until it is deleted")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const String paths[] = {"Source/Hash.hpp"};
	DepotResult<ChangeId> change = AddAndSubmit(depot, fixture.Workspace, fixture.Admin, paths, "Add hash");
	REQUIRE(change.has_value());

	for (const char* clash : {"Source/Hash.hpp", "source/hash.HPP", "Source/Hash.hpp/Inner.h", "SOURCE"})
	{
		DepotResult<Array<DepotOpenedFile>> refused = OpenAdds(depot, fixture.Workspace, fixture.Admin, {clash});
		REQUIRE_FALSE(refused.has_value());
		CHECK_MESSAGE(refused.error().Code() == EErrorCode::AlreadyExists, clash);
	}

	CHECK(OpenAdds(depot, fixture.Workspace, fixture.Admin, {"Source/hash.cpp"}).has_value());
}
