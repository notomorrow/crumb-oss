// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/CDF/CDFDocument.hpp>
#include <Core/CDF/CompilerError.hpp>

using namespace CR;

namespace {

constexpr const char* kRegionExample = R"(CDF 1 { Region = 1, Brush = 1, PrefabInstance = 2 }

Region "Warehouse" {
    Id = "6f1c2a9e-0b3d-4c71-9a42-2f8e1d5c7b10"
    Brushes = [
        Brush "9" {
            Role = Structural
            Position = (2, 0, -3.5)
            Rotation = (0, 0, 0, 1)
            Material = Ref("9f2c41e0-6b1a-4c55-8d0e-3a7b9c2f1e64", "Materials/Concrete_01")
            Planes = [
                Plane { Normal = (1, 0, 0), Distance = 4.25, Texture = (0, 0, 1, 1, 0) }
                Plane { Normal = (-1, 0, 0), Distance = 0.75, Material = Ref("1b7e5c02-93d4-4a0f-b6e1-5d8c2a4f7e19", "Materials/Concrete_Dirty"), Texture = (0, 0, 1, 1, 0) }
            ]
        }
    ]
    Placements = [
        PrefabInstance 0x51c09e7a3b2d4f10 {
            Prefab = Ref("c1d7a2e4-5f60-4b8a-9e3c-7d2b1a0f9e85", "Prefabs/Door_Wood")
            Transform = { Position = (2, 0, -3.5), Rotation = (0, 0.7071067811865476, 0, 0.7071067811865476), Scale = 1 }
            Overrides = [
                Override { Member = 0x2, Field = "Light.Color", Value = (1, 0.8, 0.6) }
            ]
        }
    ]
}
)";

} // namespace

TEST_CASE("The worked region example parses and writes back byte-identical")
{
	ErrorList errors;
	const CDFDocument document = ReadCDFDocument(kRegionExample, "Region.cdf", errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(WriteCDFDocument(document) == kRegionExample);
}

TEST_CASE("Writing back a parsed file keeps its references and expressions")
{
	constexpr const char* kSource = R"(Flags = { Unlit = 1, Lit = 2 }
Material = { Mask = $Flags.Unlit | $Flags.Lit, Copy = $Flags }
)";

	ErrorList errors;
	const CDFDocument document = ReadCDFDocument(kSource, "Refs.cdf", errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(WriteCDFDocument(document) == kSource);
}

TEST_CASE("Top-level names that aren't identifiers are written quoted and read back")
{
	constexpr const char* kSource = R"("a b" = 1
Plain = 2
)";

	ErrorList errors;
	const CDFDocument document = ReadCDFDocument(kSource, "Names.cdf", errors);
	REQUIRE_FALSE(errors.HasErrors());

	const String written = WriteCDFDocument(document);
	CHECK(written == kSource);

	ErrorList reread_errors;
	const CDFDocument reread = ReadCDFDocument(written.View(), "Names.cdf", reread_errors);
	CHECK_FALSE(reread_errors.HasErrors());
	CHECK(reread.Root.GetMemberValue<int32>("a b", 0) == 1);
}

TEST_CASE("Type versions are written with format version 0 and read back")
{
	CDFDocument document;
	document.TypeVersions.PushBack(CDFTypeVersion{"Brush", 3});

	const String written = WriteCDFDocument(document);

	ErrorList errors;
	const CDFDocument reread = ReadCDFDocument(written.View(), "Versions.cdf", errors);
	CHECK_FALSE(errors.HasErrors());
	CHECK(reread.GetTypeVersion("Brush") == 3);
}
