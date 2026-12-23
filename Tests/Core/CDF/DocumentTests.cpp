// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/CDF/CDFDocument.hpp>
#include <Core/Format.hpp>

#include <chrono>
#include <cmath>
#include <limits>

using namespace CR;

TEST_CASE("A document reads its header, typed objects and untyped entries")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		R"(CDF 1 { Region = 1, PrefabInstance = 2 }

Region "Warehouse" {
    Id = "6f1c2a9e"
    Brushes = [
        Brush "9" {
            Role = Structural
            Material = Ref("9f2c", "Materials/Concrete_01")
            Planes = [
                Plane { Normal = (1, 0, 0), Distance = 4.25, Texture = (0, 0, 1, 1, 0) }
            ]
        }
    ]
    Transform = { Position = (2, 0, -3.5), Scale = 1 }
}
Gravity = -9.81; Name = 'Level';
)",
		"Region.cdf",
		errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(document.FormatVersion == 1);
	CHECK(document.GetTypeVersion("PrefabInstance") == 2);
	CHECK(document.GetTypeVersion("Brush") == 0);

	CDFNode* region = document.GetFirstObject();
	REQUIRE(region != nullptr);
	CHECK(region->Text == "Region");
	CHECK(region->Header->Value == "Warehouse");
	CHECK(region->GetMemberValue<String>("Id", String()) == "6f1c2a9e");

	const CDFNode* brush = region->GetMember("Brushes")->Elements[0].Get();
	CHECK(brush->Text == "Brush");
	CHECK(brush->Header->Is(ETokenClass::String));
	CHECK(brush->Header->Value == "9");
	CHECK(brush->GetMember("Role")->Type == ECDFNodeType::Ident);
	CHECK(brush->GetMember("Material")->Type == ECDFNodeType::Call);
	CHECK(brush->GetMember("Material")->Text == "Ref");
	CHECK(brush->GetMember("Material")->Elements.Size() == 2);

	const CDFNode* plane = brush->GetMember("Planes")->Elements[0].Get();
	CHECK(plane->Text == "Plane");
	CHECK(plane->GetMember("Normal")->Type == ECDFNodeType::Tuple);
	CHECK(plane->GetMember("Normal")->Elements[0]->GetValue<float64>(0.0) == 1.0);
	CHECK(plane->GetMemberValue<float64>("Distance", 0.0) == 4.25);
	CHECK(plane->GetMember("Texture")->Elements.Size() == 5);

	CHECK(region->GetMember("Transform")->GetMemberValue<int32>("Scale", 0) == 1);
	CHECK(document.Root.GetMemberValue<float64>("Gravity", 0.0) == -9.81);
	CHECK(document.Root.GetMemberValue<String>("Name", String()) == "Level");
	CHECK(document.Root.GetMemberValue<int32>("Missing", 7) == 7);
}

TEST_CASE("The header is read after leading includes, and included headers are merged")
{
	const auto loader = [](StringView path) -> Optional<String> {
		if (path == StringView("Shared.cdf"))
		{
			return String("Shared = 1");
		}

		if (path == StringView("Brush.cdf"))
		{
			return String("CDF 2 { Brush = 4 }\nBrushCount = 1");
		}

		if (path == StringView("Old.cdf"))
		{
			return String("CDF 2 { Region = 1 }");
		}

		return {};
	};

	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"#include \"Shared.cdf\"\nCDF 2 { Region = 3 }\n#include \"Brush.cdf\"\nRegion { }",
		"Main.cdf",
		errors,
		loader);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(document.FormatVersion == 2);
	CHECK(document.GetTypeVersion("Region") == 3);
	CHECK(document.GetTypeVersion("Brush") == 4);
	CHECK(document.Root.GetMemberValue<int32>("Shared", 0) == 1);
	CHECK(document.Root.GetMemberValue<int32>("BrushCount", 0) == 1);
	REQUIRE(document.GetFirstObject() != nullptr);
	CHECK(document.GetFirstObject()->Text == "Region");

	ErrorList conflict_errors;
	CDFDocument conflict = ReadCDFDocument(
		"CDF 2 { Region = 3 }\n#include \"Old.cdf\"",
		"Main.cdf",
		conflict_errors,
		loader);

	REQUIRE(conflict_errors.Size() == 1);
	CHECK(conflict_errors.GetErrors()[0].FileName == "Old.cdf");
	CHECK(conflict.GetTypeVersion("Region") == 3);
	CHECK(conflict.GetFirstObject() == nullptr);
}

TEST_CASE("References copy earlier and later values, and cycles are reported")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		R"(
Flags = { Unlit = 1, ShadowCaster = 4 }
Colors = [ (1, 0, 0), (0, 1, 0) ]
Material = { Mask = ($Flags.Unlit | $Flags.ShadowCaster), Tint = $Colors[1], Copy = $Later }
Later = { Value = 3 }
Loop = { Self = $Loop }
Bad = $Nowhere
)",
		"Refs.cdf",
		errors);

	const CDFNode* material = document.Root.GetMember("Material");
	const CDFNode* mask = material->GetMember("Mask");
	REQUIRE(mask->Type == ECDFNodeType::Tuple);
	REQUIRE(mask->Elements[0]->Type == ECDFNodeType::Expression);
	CHECK(mask->Elements[0]->Elements[1]->Resolve().GetValue<int32>(0) == 4);

	CHECK(material->GetMember("Tint")->Resolve().Elements[1]->GetValue<int32>(0) == 1);
	CHECK(material->GetMember("Copy")->Resolve().GetMemberValue<int32>("Value", 0) == 3);
	CHECK(material->GetMember("Copy")->Type == ECDFNodeType::Reference);

	REQUIRE(errors.Size() == 2);
	CHECK(errors.GetErrors()[0].Message == "Reference $Loop is part of a cycle");
	CHECK(errors.GetErrors()[1].Message == "Reference $Nowhere names nothing");
	CHECK(errors.GetErrors()[1].Line == 7);
}

TEST_CASE("An error at the end of the input names the last token's place")
{
	ErrorList errors;
	ReadCDFDocument("A = 1\nB =", "End.cdf", errors);

	REQUIRE(errors.Size() == 1);
	CHECK(errors.GetErrors()[0].FileName == "End.cdf");
	CHECK(errors.GetErrors()[0].Line == 2);
	CHECK(errors.GetErrors()[0].Column == 3);
}

TEST_CASE("Reference paths step into arrays with a number after a dot")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"Colors = [(1, 0, 0), (0, 1, 0)]\nA = [{ x = 3 }]\nG = $Colors.1.1\nX = $A.0.x",
		"Paths.cdf",
		errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(document.Root.GetMemberValue<int32>("G", 0) == 1);
	CHECK(document.Root.GetMemberValue<int32>("X", 0) == 3);
}

TEST_CASE("A reference path passes through references that aren't resolved yet")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument("C = $B.X\nB = $A\nA = { X = 4 }", "Through.cdf", errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(document.Root.GetMemberValue<int32>("C", 0) == 4);

	ErrorList bad_errors;
	ReadCDFDocument("Z = $Bad.Q\nBad = $Nowhere\nSelf = $Self.X", "Through.cdf", bad_errors);

	REQUIRE(bad_errors.Size() == 2);
	CHECK(bad_errors.GetErrors()[0].Message == "Reference $Nowhere names nothing");
	CHECK(bad_errors.GetErrors()[0].Line == 2);
	CHECK(bad_errors.GetErrors()[1].Message == "Reference $Self.X is part of a cycle");
}

TEST_CASE("A reference that fails is reported once, however often it is used")
{
	ErrorList errors;
	ReadCDFDocument("Bad = $Nowhere\nX = $Bad\nY = $Bad\nZ = $Bad", "Once.cdf", errors);

	REQUIRE(errors.Size() == 1);
	CHECK(errors.GetErrors()[0].Message == "Reference $Nowhere names nothing");
	CHECK(errors.GetErrors()[0].Line == 1);
}

TEST_CASE("A minus negates inf, nan, parentheses and references, and writes back as it was read")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"A = -inf\nB = -nan\nC = -(1)\nD = -$Five\nE = -$Half\nF = - -3\nFive = 5\nHalf = 0.5",
		"Minus.cdf",
		errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(document.Root.GetMemberValue<float64>("A", 0.0) == -std::numeric_limits<float64>::infinity());
	CHECK(std::isnan(document.Root.GetMemberValue<float64>("B", 0.0)));
	CHECK(document.Root.GetMemberValue<int32>("C", 0) == -1);
	CHECK(document.Root.GetMemberValue<int32>("D", 0) == -5);
	CHECK(document.Root.GetMemberValue<float64>("E", 0.0) == -0.5);
	CHECK(document.Root.GetMemberValue<int32>("F", 0) == 3);
	CHECK(document.Root.GetMember("D")->Type == ECDFNodeType::Reference);

	const String text = WriteCDFDocument(document);
	CHECK(text.View().Contains(StringView("A = -inf")));
	CHECK(text.View().Contains(StringView("D = -$Five")));

	ErrorList bad_errors;
	ReadCDFDocument("Name = \"text\"\nX = -$Name\nY = -\"text\"", "Minus.cdf", bad_errors);

	REQUIRE(bad_errors.Size() == 2);
	CHECK(bad_errors.GetErrors()[0].Line == 3);
	CHECK(bad_errors.GetErrors()[1].Line == 2);
}

TEST_CASE("A long run of minuses stops at the nesting limit")
{
	String source("A = ");

	for (int32 index = 0; index < 100000; ++index)
	{
		source.Append(StringView("- "));
	}

	source.Append(StringView("1\nB = 2"));

	ErrorList errors;
	CDFDocument document = ReadCDFDocument(source.View(), "Deep.cdf", errors);

	REQUIRE(errors.Size() == 1);
	CHECK(errors.GetErrors()[0].Message.View().StartsWith(StringView("Values nest more than")));
	CHECK(document.Root.GetMemberValue<int32>("B", 0) == 2);
}

TEST_CASE("A bad entry is skipped and the next one still reads")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"A = 1\nB = = 2\nC = 3\nD = [1, 2\nE = { F = }\nG = true; H = -(4)",
		"Bad.cdf",
		errors);

	CHECK(document.Root.GetMemberValue<int32>("A", 0) == 1);
	CHECK(document.Root.GetMember("B") == nullptr);
	CHECK(document.Root.GetMemberValue<int32>("C", 0) == 3);
	CHECK(document.Root.GetMemberValue<bool>("G", false));
	CHECK(errors.HasErrors());
	CHECK(errors.GetErrors()[0].Line == 2);
}

TEST_CASE("A stray closing bracket is skipped without eating the entries after it")
{
	ErrorList errors;
	CDFDocument top_level = ReadCDFDocument("A = 1\n]\nB = 2", "Stray.cdf", errors);

	CHECK(top_level.Root.GetMemberValue<int32>("A", 0) == 1);
	CHECK(top_level.Root.GetMemberValue<int32>("B", 0) == 2);
	CHECK(errors.HasErrors());

	ErrorList nested_errors;
	CDFDocument nested = ReadCDFDocument("C = { D = (1, ] }\nE = 3", "Stray.cdf", nested_errors);

	REQUIRE(nested.Root.GetMember("C") != nullptr);
	CHECK(nested.Root.GetMember("C")->Type == ECDFNodeType::Object);
	CHECK(nested.Root.GetMemberValue<int32>("E", 0) == 3);
	CHECK(nested_errors.HasErrors());

	ErrorList integer_errors;
	CDFDocument integer_named = ReadCDFDocument("A = = 1\n0 = 5", "Stray.cdf", integer_errors);

	CHECK(integer_named.Root.GetMemberValue<int32>("0", 0) == 5);
	CHECK(integer_errors.HasErrors());
}

TEST_CASE("A missing value is reported on its own line and doesn't take the next entry")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument("A =\nB = 2", "Missing.cdf", errors);

	CHECK(document.Root.GetMember("A") == nullptr);
	CHECK(document.Root.GetMemberValue<int32>("B", 0) == 2);
	REQUIRE(errors.Size() == 1);
	CHECK(errors.GetErrors()[0].Message == "Expected a value");
	CHECK(errors.GetErrors()[0].Line == 1);
}

TEST_CASE("A reference holds a copy of its target, so it outlives the target and the document")
{
	ErrorList errors;
	CDFNode user;

	{
		CDFDocument document = ReadCDFDocument(
			"Target = { A = 1, B = { C = 2 } }\nUser = { X = $Target.A, Y = $Target.B }",
			"Copies.cdf",
			errors);
		REQUIRE_FALSE(errors.HasErrors());
		REQUIRE(document.Root.RemoveMember("Target"));

		const CDFNode* x = document.Root.GetMember("User")->GetMember("X");
		CHECK(x->Resolve().GetValue<int32>(0) == 1);

		user = *document.Root.GetMember("User");
	}

	CHECK(user.GetMember("X")->Resolve().GetValue<int32>(0) == 1);
	CHECK(user.GetMember("Y")->Resolve().GetMemberValue<int32>("C", 0) == 2);
}

TEST_CASE("Untyped access clamps a float to the integer type's range")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"Big = 1e19, Edge = 9223372036854775808.0, Low = -inf, Nan = nan",
		"Wide.cdf",
		errors);
	REQUIRE_FALSE(errors.HasErrors());

	CHECK(document.Root.GetMemberValue<uint64>("Big", 0) == 10000000000000000000ull);
	CHECK(document.Root.GetMemberValue<int64>("Big", -1) == std::numeric_limits<int64>::max());
	CHECK(document.Root.GetMemberValue<int64>("Edge", -1) == std::numeric_limits<int64>::max());
	CHECK(document.Root.GetMemberValue<int32>("Low", -1) == std::numeric_limits<int32>::min());
	CHECK(document.Root.GetMemberValue<int32>("Nan", -1) == -1);
}

TEST_CASE("Untyped access reads numbers as binding does")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"Hex = 0x10, Whole = 2.0, Half = 2.5, Flags = (1 | 4), Ref = $Flags",
		"Values.cdf",
		errors);
	REQUIRE_FALSE(errors.HasErrors());

	CHECK(document.Root.GetMemberValue<float32>("Hex", 0.0f) == 16.0f);
	CHECK(document.Root.GetMemberValue<int32>("Whole", 0) == 2);
	CHECK(document.Root.GetMemberValue<int32>("Half", -1) == 2);
	CHECK(document.Root.GetMemberValue<uint32>("Flags", 0) == 5);
	CHECK(document.Root.GetMemberValue<uint32>("Ref", 0) == 5);
	CHECK(document.Root.GetMemberValue<float32>("Flags", -1.0f) == -1.0f);
}

TEST_CASE("References to references stop copying at a size limit and report it")
{
	String source("A0 = [0, 0]\n");

	for (int32 level = 1; level <= 40; ++level)
	{
		source.Append(Format("A{} = [$A{}, $A{}]\n", level, level - 1, level - 1).View());
	}

	ErrorList errors;
	CDFDocument document = ReadCDFDocument(source.View(), "Grow.cdf", errors);

	REQUIRE(errors.HasErrors());
	CHECK(errors.Size() <= 2);
	CHECK(errors.GetErrors()[0].Message.View().Contains(StringView("would copy more than")));
	CHECK(document.Root.GetMember("A1")->Elements[1]->Resolve().Elements.Size() == 2);
}

TEST_CASE("Untyped expressions clamp each operand to the type's range")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"Wide = (0x100 | 1), Negative = (-1 | 2), Fits = (0x10 | 1)",
		"Clamp.cdf",
		errors);
	REQUIRE_FALSE(errors.HasErrors());

	CHECK(document.Root.GetMemberValue<uint8>("Wide", 0) == 255);
	CHECK(document.Root.GetMemberValue<uint8>("Negative", 0) == 2);
	CHECK(document.Root.GetMemberValue<int8>("Negative", 0) == -1);
	CHECK(document.Root.GetMemberValue<uint16>("Wide", 0) == 0x101);
	CHECK(document.Root.GetMemberValue<uint8>("Fits", 0) == 0x11);
}

TEST_CASE("Untyped access clamps floats, single values and plain integers as binding does")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"Huge = (1e30 | 1), Half = (2.5 | 1), Single = (0x100), Plain = 300, Below = -5",
		"Binding.cdf",
		errors);
	REQUIRE_FALSE(errors.HasErrors());

	CHECK(document.Root.GetMemberValue<uint8>("Huge", 0) == 255);
	CHECK(document.Root.GetMemberValue<uint8>("Half", 0) == 3);
	CHECK(document.Root.GetMemberValue<uint8>("Single", 0) == 255);
	CHECK(document.Root.GetMemberValue<uint8>("Plain", 0) == 255);
	CHECK(document.Root.GetMemberValue<int8>("Plain", 0) == 127);
	CHECK(document.Root.GetMemberValue<uint8>("Below", 9) == 0);
}

TEST_CASE("A header version that isn't a 32-bit whole number is an error")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		"CDF 1 { Region = -1, Brush = 99999999999, Prefab = 2 }\nRegion { }",
		"Versions.cdf",
		errors);

	REQUIRE(errors.Size() == 2);
	CHECK(errors.GetErrors()[0].Message.View().StartsWith(StringView("-1 isn't a version")));
	CHECK(errors.GetErrors()[1].Message.View().StartsWith(StringView("99999999999 isn't a version")));
	CHECK(document.GetTypeVersion("Region") == 0);
	CHECK(document.GetTypeVersion("Prefab") == 2);

	ErrorList format_errors;
	CDFDocument bad_format = ReadCDFDocument("CDF -1 { Region = 1 }", "Format.cdf", format_errors);

	REQUIRE(format_errors.Size() == 1);
	CHECK(bad_format.FormatVersion == 0);
	CHECK(bad_format.GetTypeVersion("Region") == 1);
}

TEST_CASE("A long chain of references resolves up to a depth limit and reports past it")
{
	const auto make_chain = [](int32 links) {
		String source;

		for (int32 i = 0; i < links; ++i)
		{
			FormatTo(source, "A{} = $A{}\n", i, i + 1);
		}

		FormatTo(source, "A{} = 7\n", links);

		return source;
	};

	ErrorList short_errors;
	const CDFDocument short_chain = ReadCDFDocument(make_chain(300).View(), "Short.cdf", short_errors);
	CHECK_FALSE(short_errors.HasErrors());
	CHECK(short_chain.Root.GetMember("A0")->Resolve().GetValue<int32>(0) == 7);

	ErrorList long_errors;
	(void)ReadCDFDocument(make_chain(50000).View(), "Long.cdf", long_errors);
	REQUIRE(long_errors.HasErrors());
	CHECK(long_errors.GetErrors()[0].Message == "References chain more than 1024 deep");
}

TEST_CASE("A list element continues as a typed object, call or index only on its own line")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		R"(Mode = Fast
List = [
    Fast
    { a = 1 }
    Foo
    (1, 2)
    $Mode
    [1]
]
)",
		"Lines.cdf",
		errors);

	REQUIRE_FALSE(errors.HasErrors());

	const CDFNode* list = document.Root.GetMember("List");
	REQUIRE(list->Elements.Size() == 6);
	CHECK(list->Elements[0]->Type == ECDFNodeType::Ident);
	CHECK(list->Elements[1]->Type == ECDFNodeType::Object);
	CHECK(list->Elements[2]->Type == ECDFNodeType::Ident);
	CHECK(list->Elements[3]->Type == ECDFNodeType::Tuple);
	CHECK(list->Elements[4]->Type == ECDFNodeType::Reference);
	CHECK(list->Elements[4]->Text == "$Mode");
	CHECK(list->Elements[5]->Type == ECDFNodeType::Array);
}

TEST_CASE("Outside a list a typed object's brace may start on the next line")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(
		R"(Thing = Prop "Crate"
{
    A = 1
}
Region "Main"
{
    B = 2
}
)",
		"Brace.cdf",
		errors);

	REQUIRE_FALSE(errors.HasErrors());

	const CDFNode* thing = document.Root.GetMember("Thing");
	REQUIRE(thing != nullptr);
	CHECK(thing->Type == ECDFNodeType::Object);
	CHECK(thing->Text == "Prop");

	REQUIRE(document.Root.Members.Size() == 2);
	const CDFNode* region = document.Root.Members[1].pValue.Get();
	CHECK(document.Root.Members[1].Name.IsEmpty());
	CHECK(region->Type == ECDFNodeType::Object);
	CHECK(region->Text == "Region");
}

TEST_CASE("Untyped float reads take integer text as a float, keeping its size and sign")
{
	ErrorList errors;
	const CDFDocument document = ReadCDFDocument("Big = 100000000000000000000\nZero = -0\nHex = 0x10\n", "F.cdf", errors);
	REQUIRE_FALSE(errors.HasErrors());

	CHECK(document.Root.GetMember("Big")->GetValue<float64>(0.0) == 1e20);

	const float64 zero = document.Root.GetMember("Zero")->GetValue<float64>(1.0);
	CHECK(zero == 0.0);
	CHECK(std::signbit(zero));

	CHECK(document.Root.GetMember("Hex")->GetValue<float32>(0.0f) == 16.0f);
}

TEST_CASE("Setting a member to a value that lives inside it keeps the value")
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument("A = { Inner = { X = 5, Y = 6 } }\n", "Set.cdf", errors);
	REQUIRE_FALSE(errors.HasErrors());

	CDFNode& inner = *document.Root.GetMember("A")->GetMember("Inner");
	const CDFNode& set = document.Root.SetMember("A", std::move(inner));

	CHECK(set.GetMemberValue<int32>("X", 0) == 5);
	CHECK(set.GetMemberValue<int32>("Y", 0) == 6);
	CHECK(document.Root.GetMember("A")->GetMember("Inner") == nullptr);
}

TEST_CASE("Forty thousand references to the last of forty thousand names resolve in well under a second")
{
	constexpr int32 kCount = 40000;
	String text;

	for (int32 index = 0; index < kCount; ++index)
	{
		FormatTo(text, "Name{} = {}\n", index, index);
	}

	for (int32 index = 0; index < kCount; ++index)
	{
		FormatTo(text, "Ref{} = $Name{}\n", index, kCount - 1);
	}

	const auto start = std::chrono::steady_clock::now();
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(text.View(), "Many.cdf", errors);
	const auto elapsed = std::chrono::steady_clock::now() - start;

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() < 1000);
	REQUIRE(document.Root.Members.Size() == size_t(kCount) * 2);
	CHECK(document.Root.Members[0].Name.View() == StringView("Name0"));
	CHECK(document.Root.Members[kCount].Name.View() == StringView("Ref0"));
	CHECK(document.Root.GetMember("Ref123")->Resolve().GetValue<int32>(0) == kCount - 1);
}

TEST_CASE("Member lookup on a node with many members follows adds, removals, renames and duplicate names")
{
	CDFNode node;

	for (int32 index = 0; index < 40; ++index)
	{
		node.SetMember(Format("Member{}", index).View(), CDFNode::MakeLiteral(ECDFNodeType::Integer, Format("{}", index).View()));
	}

	CHECK(node.GetMemberValue<int32>("Member39", -1) == 39);
	CHECK(node.GetMember("Missing") == nullptr);

	CHECK(node.RemoveMember("Member10"));
	CHECK(node.GetMember("Member10") == nullptr);
	CHECK(node.GetMemberValue<int32>("Member11", -1) == 11);
	CHECK(node.Members[10].Name.View() == StringView("Member11"));

	CHECK(node.RenameMember("Member20", "Renamed"));
	CHECK(node.GetMember("Member20") == nullptr);
	CHECK(node.GetMemberValue<int32>("Renamed", -1) == 20);

	node.Members.PushBack(CDFMember{"Member5", MakeUnique<CDFNode>(CDFNode::MakeLiteral(ECDFNodeType::Integer, "500")), SourceLocation()});
	CHECK(node.GetMemberValue<int32>("Member5", -1) == 5);

	node.Members.PushBack(CDFMember{"Late", MakeUnique<CDFNode>(CDFNode::MakeLiteral(ECDFNodeType::Integer, "7")), SourceLocation()});
	CHECK(node.GetMemberValue<int32>("Late", -1) == 7);

	CDFNode copy = node;
	CHECK(copy.GetMemberValue<int32>("Late", -1) == 7);
	CDFNode moved = std::move(copy);
	CHECK(moved.GetMemberValue<int32>("Renamed", -1) == 20);
}
