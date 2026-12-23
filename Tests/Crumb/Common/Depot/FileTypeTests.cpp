// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Depot/TypeMap.hpp>

using namespace CR;

TEST_CASE("File types parse from text, with Binary exclusive unless the text says otherwise")
{
	struct Case
	{
		StringView Text;
		EFileTypeBase Base;
		EFileTypeFlags Flags;
		uint32 KeepHead;
		StringView Canonical;
	};

	const Case cases[] = {
		{"Text", EFileTypeBase::Text, EFileTypeFlags::None, 0, "Text"},
		{"Binary", EFileTypeBase::Binary, EFileTypeFlags::Exclusive, 0, "Binary"},
		{"Binary+Exclusive", EFileTypeBase::Binary, EFileTypeFlags::Exclusive, 0, "Binary"},
		{"Binary-Exclusive", EFileTypeBase::Binary, EFileTypeFlags::None, 0, "Binary-Exclusive"},
		{"Binary+Exclusive+KeepHead=4", EFileTypeBase::Binary, EFileTypeFlags::Exclusive, 4, "Binary+KeepHead=4"},
		{"Binary+KeepHead=4", EFileTypeBase::Binary, EFileTypeFlags::Exclusive, 4, "Binary+KeepHead=4"},
		{"Text+Exclusive", EFileTypeBase::Text, EFileTypeFlags::Exclusive, 0, "Text+Exclusive"},
		{"Text+Executable", EFileTypeBase::Text, EFileTypeFlags::Executable, 0, "Text+Executable"},
		{"Text+Writable+Executable",
		 EFileTypeBase::Text,
		 EFileTypeFlags::Writable | EFileTypeFlags::Executable,
		 0,
		 "Text+Executable+Writable"},
		{"Binary-Exclusive+Writable+KeepHead=1",
		 EFileTypeBase::Binary,
		 EFileTypeFlags::Writable,
		 1,
		 "Binary-Exclusive+Writable+KeepHead=1"},
		{"binary + executable + keephead = 12",
		 EFileTypeBase::Binary,
		 EFileTypeFlags::Exclusive | EFileTypeFlags::Executable,
		 12,
		 "Binary+Executable+KeepHead=12"},
	};

	for (const Case& entry : cases)
	{
		INFO(doctest::String(entry.Text.Data(), static_cast<unsigned>(entry.Text.Size())));
		Result<FileType> type = FileType::Parse(entry.Text);
		REQUIRE(type.has_value());
		CHECK(type->Base == entry.Base);
		CHECK(type->Flags == entry.Flags);
		CHECK(type->KeepHead == entry.KeepHead);
		CHECK(type->ToString() == entry.Canonical);
		CHECK(Format("{}", *type) == entry.Canonical);

		Result<FileType> again = FileType::Parse(type->ToString().View());
		REQUIRE(again.has_value());
		CHECK(*again == *type);
	}

	CHECK(FileType::Default(EFileTypeBase::Binary).HasFlag(EFileTypeFlags::Exclusive));
	CHECK_FALSE(FileType::Default(EFileTypeBase::Text).HasFlag(EFileTypeFlags::Exclusive));
}

TEST_CASE("Every combination of base, flags and KeepHead writes text that reads back the same")
{
	const uint32 keep_heads[] = {0, 1, 4, kMaxKeepHead};

	for (const EFileTypeBase base : {EFileTypeBase::Text, EFileTypeBase::Binary})
	{
		for (uint32 bits = 0; bits <= std::to_underlying(kAllFileTypeFlags); ++bits)
		{
			for (const uint32 keep_head : keep_heads)
			{
				FileType type;
				type.Base = base;
				type.Flags = static_cast<EFileTypeFlags>(bits);
				type.KeepHead = keep_head;
				const String text = type.ToString();
				INFO(doctest::String(text.CStr()));
				Result<FileType> parsed = FileType::Parse(text.View());
				REQUIRE(parsed.has_value());
				CHECK(*parsed == type);
			}
		}
	}
}

TEST_CASE("Malformed file types are refused with a message")
{
	const char* const refused[] = {
		"",
		"Texty",
		"+Exclusive",
		"Exclusive",
		"Text+",
		"Text+Bogus",
		"Text-Exclusive",
		"Text-Executable",
		"Binary-Writable",
		"Binary+Exclusive+Exclusive",
		"Binary+Exclusive-Exclusive",
		"Text+Executable+Executable",
		"Binary+KeepHead",
		"Binary+KeepHead=",
		"Binary+KeepHead=0",
		"Binary+KeepHead=-1",
		"Binary+KeepHead=x",
		"Binary+KeepHead=4+KeepHead=5",
		"Binary-KeepHead=4",
		"Binary+KeepHead=1000001",
		"Binary+KeepHead=99999999999",
		"Binary+Exclusive=1",
		"Binary+None",
	};

	for (const char* text : refused)
	{
		INFO(doctest::String(text));
		Result<FileType> type = FileType::Parse(text);
		REQUIRE_FALSE(type.has_value());
		CHECK_FALSE(type.error().Message().IsEmpty());
	}
}

TEST_CASE("File actions are the seven Depot.md lists with fixed values")
{
	CHECK(GetEnum<EFileAction>().Count() == 7);
	CHECK(std::to_underlying(EFileAction::Add) == 0);
	CHECK(std::to_underlying(EFileAction::Integrate) == 6);
	CHECK(Format("{}", EFileAction::MoveDelete) == "MoveDelete");
	CHECK(IsRemovingAction(EFileAction::Delete));
	CHECK(IsRemovingAction(EFileAction::MoveDelete));
	CHECK_FALSE(IsRemovingAction(EFileAction::MoveAdd));
	CHECK_FALSE(IsRemovingAction(EFileAction::Branch));
}

TEST_CASE("The type map finds the last matching row's type")
{
	TypeMap map;
	REQUIRE(map.AddRow("//.../*.cdf", "Text").has_value());
	REQUIRE(map.AddRow("//.../*.level", "Binary+Exclusive").has_value());
	REQUIRE(map.AddRow("//Game/.../Intermediate/Bake/...", "Binary+KeepHead=4").has_value());
	REQUIRE(map.AddRow("//Game/Main/Special/*.cdf", "Text+Writable").has_value());
	CHECK(map.Rows().Size() == 4);

	struct Case
	{
		StringView Path;
		bool bFound;
		StringView Type;
	};

	const Case cases[] = {
		{"//Game/Main/Config/Game.cdf", true, "Text"},
		{"//Game/Main/Config/GAME.CDF", true, "Text"},
		{"//Game/Main/Content/Forest.level", true, "Binary"},
		{"//Game/Main/Art/Intermediate/Bake/Forest.level", true, "Binary+KeepHead=4"},
		{"//Game/Main/Art/Intermediate/Bake/x.bin", true, "Binary+KeepHead=4"},
		{"//Other/Main/Art/Intermediate/Bake/x.bin", false, ""},
		{"//Game/Main/Special/a.cdf", true, "Text+Writable"},
		{"//Game/Main/Special/Sub/a.cdf", true, "Text"},
		{"//Game/Main/Source/Main.cpp", false, ""},
	};

	for (const Case& entry : cases)
	{
		INFO(doctest::String(entry.Path.Data(), static_cast<unsigned>(entry.Path.Size())));
		Result<DepotPath> path = DepotPath::Parse(entry.Path);
		REQUIRE(path.has_value());
		Optional<FileType> type = map.Find(*path);
		REQUIRE(type.HasValue() == entry.bFound);

		if (entry.bFound)
		{
			CHECK(type->ToString() == entry.Type);
		}
	}
}

TEST_CASE("The type map refuses stream patterns and bad types")
{
	TypeMap map;
	Result<> stream_pattern = map.AddRow("Content/*.level", "Binary");
	REQUIRE_FALSE(stream_pattern.has_value());
	CHECK(stream_pattern.error().Message().Contains("must start with //"));

	Result<> bad_type = map.AddRow("//.../*.level", "Binary+Shiny");
	REQUIRE_FALSE(bad_type.has_value());
	CHECK(bad_type.error().Message().Contains("Shiny"));

	CHECK_FALSE(map.AddRow("//.../a?b", "Text").has_value());
	CHECK(map.Rows().IsEmpty());
}
