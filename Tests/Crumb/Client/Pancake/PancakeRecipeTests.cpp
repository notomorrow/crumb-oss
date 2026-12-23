// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Client/Pancake/InstalledPancake.hpp>
#include <Crumb/Client/Pancake/PancakeRecipe.hpp>
#include <Shared/TempPath.hpp>

using namespace CR;

TEST_CASE("PancakeRecipe: needs, steps, output and run are read")
{
	const Result<PancakeRecipe> recipe = PancakeRecipe::Parse(R"(
Pancake {
	Needs = {
		glue = "//glue/Main"
		"crumb" = "//crumb/Main@1180"
	}
	Build = {
		Steps = ["cmake --build --preset dev", "cmake --install build --prefix out"]
		Output = "out/bin"
		Run = "beans"
	}
	Windows = {
		Steps = ["powershell -File Scripts/Pack.ps1 -Version {Version}"]
		Output = "build\\package"
	}
}
)");

	if (!recipe)
	{
		FAIL(std::string(recipe.error().Message().Data(), recipe.error().Message().Size()));
	}

	REQUIRE(recipe->Needs.Size() == 2);
	CHECK(recipe->Needs[0].Folder == "glue");
	CHECK(recipe->Needs[0].Stream == "//glue/Main");
	CHECK_FALSE(recipe->Needs[0].Change.HasValue());
	CHECK(recipe->Needs[1].Stream == "//crumb/Main");
	REQUIRE(recipe->Needs[1].Change.HasValue());
	CHECK(*recipe->Needs[1].Change == ChangeId(1180));

	REQUIRE(recipe->Build.HasValue());
	CHECK(recipe->Build->Steps.Size() == 2);
	CHECK(recipe->Build->Output == "out/bin");
	CHECK(recipe->Build->Run == "beans");
	REQUIRE(recipe->Windows.HasValue());
	CHECK(recipe->Windows->Output == "build/package");
	CHECK(recipe->Windows->Run.IsEmpty());

	const Result<PancakeBuildRecipe> here = recipe->GetForThisPlatform();
	REQUIRE(here.has_value());
#if CR_PLATFORM_WINDOWS
	CHECK(here->Output == "build/package");
#else
	CHECK(here->Output == "out/bin");
#endif
}

TEST_CASE("PancakeRecipe: mistakes are refused with their place in the file")
{
	const char* refused[] = {
		"",
		"Workspace { }",
		"Pancake { Colour = \"red\" }",
		"Pancake { Build = { Steps = [\"x\"] } }",
		"Pancake { Build = { Output = \"out\" } }",
		"Pancake { Build = { Steps = [] Output = \"out\" } }",
		"Pancake { Build = { Steps = [1] Output = \"out\" } }",
		"Pancake { Build = { Steps = [\"x\"] Output = \"../out\" } }",
		"Pancake { Build = { Steps = [\"x\"] Output = \"/out\" } }",
		"Pancake { Build = { Steps = [\"x\"] Output = \"C:/out\" } }",
		"Pancake { Build = { Steps = [\"x\"] Output = \"out\" Run = \"../x\" } }",
		"Pancake { Build = { Steps = [\"x\"] Output = \"out\" Walk = \"x\" } }",
		"Pancake { Needs = { glue = \"glue\" } }",
		"Pancake { Needs = { glue = \"//glue/Main@soon\" } }",
		"Pancake { Needs = { \"../glue\" = \"//glue/Main\" } }",
		"Pancake { Needs = [\"//glue/Main\"] }"};

	for (const char* text : refused)
	{
		CHECK_MESSAGE(!PancakeRecipe::Parse(text).has_value(), text);
	}

	const Result<PancakeRecipe> located = PancakeRecipe::Parse("Pancake {\n\tColour = \"red\"\n}\n", "Pancake.cdf");
	REQUIRE_FALSE(located.has_value());
	CHECK(located.error().Message().StartsWith("Pancake.cdf:2:"));

	const Result<PancakeRecipe> empty = PancakeRecipe::Parse("Pancake { }");
	REQUIRE(empty.has_value());
	CHECK_FALSE(empty->GetForThisPlatform().has_value());
}

TEST_CASE("InstalledPancake: a folder's .pancake reads back as it was written")
{
	TempPath folder("InstalledPancake", true);
	const Result<Optional<InstalledPancake>> none = InstalledPancake::Load(folder.View());
	REQUIRE(none.has_value());
	CHECK_FALSE(none->HasValue());

	InstalledPancake pancake;
	pancake.Server = "127.0.0.1:2786";
	pancake.Stack = "beans";
	pancake.Version = "1.4.0";
	pancake.Number = 7;
	pancake.Change = ChangeId(1180);
	pancake.Run = "beans.exe";
	pancake.Files.PushBack(String("beans.exe"));
	pancake.Files.PushBack(String("Assets/A \"quoted\" n\xC3\xA9.txt"));
	REQUIRE(pancake.Save(folder.View()).has_value());

	const Result<Optional<InstalledPancake>> back = InstalledPancake::Load(folder.View());
	REQUIRE(back.has_value());
	REQUIRE(back->HasValue());
	CHECK((*back)->IsSamePancake(pancake));
	CHECK((*back)->Run == "beans.exe");
	CHECK((*back)->Files == pancake.Files);

	pancake.Change = ChangeId(1181);
	CHECK_FALSE((*back)->IsSamePancake(pancake));

	CHECK_FALSE(InstalledPancake::Parse("InstalledPancake { Stack = \"beans\" }").has_value());
	CHECK_FALSE(InstalledPancake::Parse("InstalledPancake { Stack = \"beans\" Version = \"1\" Run = \"../x\" }").has_value());
}
