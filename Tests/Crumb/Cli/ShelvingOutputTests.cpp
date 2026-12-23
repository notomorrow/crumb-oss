// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Crumb/Cli/CliOutput.hpp>
#include <Crumb/Cli/ShelveApplet.hpp>
#include <Crumb/Cli/ShelvesApplet.hpp>
#include <Crumb/Cli/UnshelveApplet.hpp>

using namespace CR;
using namespace CR::Cli;

TEST_CASE("Every step 5 shelving command finds its applet by name")
{
	CHECK(FindApplet("shelve") == &GetAppletInfo<ShelveApplet>());
	CHECK(FindApplet("unshelve") == &GetAppletInfo<UnshelveApplet>());
	CHECK(FindApplet("shelves") == &GetAppletInfo<ShelvesApplet>());
}

TEST_CASE("Shelving CLI output formats shelves, unshelve refusals with changes between, and submit-shelf")
{
	CHECK(FormatAge(45) == "45s");
	CHECK(FormatAge(180) == "3m");
	CHECK(FormatAge(7200) == "2h");
	CHECK(FormatAge(3 * 86400) == "3d");

	ShelfRecord shelf;
	shelf.Change = PendingChangeId(31);
	shelf.OwnerName = "alice";
	shelf.WorkspaceName = "alice-mac";
	shelf.Stream = "//Game/Main";
	shelf.Time = 1000;
	shelf.FileCount = 2;
	shelf.TotalBytes = 2048;
	shelf.Description = "WIP combat tuning";

	const Array<OutputLine> shelf_list = DescribeShelves(Span<const ShelfRecord>(&shelf, 1), 1000 + 3600 * 5);
	REQUIRE(shelf_list.Size() == 1);
	CHECK(shelf_list[0].State == "shelf");
	CHECK(shelf_list[0].Path == "p31");
	CHECK(shelf_list[0].Detail.View().Contains("alice@alice-mac"));
	CHECK(shelf_list[0].Detail.View().Contains("age 5h"));
	CHECK(shelf_list[0].Detail.View().Contains("2 file(s)"));

	UnshelveResult unshelve;
	unshelve.ShelfChange = PendingChangeId(31);
	UnshelveFileResult& refused = unshelve.Files.EmplaceBack();
	refused.Opened.StreamPath = "Art/Boss.bin";
	refused.Opened.Refusal = EErrorCode::OutOfDate;
	refused.Outcome = EUnshelveOutcome::Refused;
	refused.ChangesBetween.PushBack(ChangeId(14));
	refused.ChangesBetween.PushBack(ChangeId(15));
	refused.RefusalDetail = "exclusive file has newer revisions since base 13";

	UnshelveFileResult& scheduled = unshelve.Files.EmplaceBack();
	scheduled.Opened.StreamPath = "Source/Combat.cpp";
	scheduled.Opened.Action = EFileAction::Edit;
	scheduled.Opened.bNeedsResolve = true;
	scheduled.Outcome = EUnshelveOutcome::ScheduleShelfResolve;

	const Array<OutputLine> unshelve_lines = DescribeUnshelveResult(unshelve);
	REQUIRE(unshelve_lines.Size() == 2);
	CHECK(unshelve_lines[0].State == "refused");
	CHECK(unshelve_lines[0].Detail.View().Contains("14, 15"));
	CHECK(unshelve_lines[1].State == "needs-resolve");
	CHECK(unshelve_lines[1].Detail.View().Contains("p31"));

	SubmitShelfClientResult sub;
	sub.Change = ChangeId(42);
	sub.ShelfChange = PendingChangeId(31);
	sub.Files.PushBack(SubmittedFile{String("Source/Combat.cpp"), EFileAction::Edit, FileType::Default(EFileTypeBase::Text), {}, 100});
	const Array<OutputLine> sub_lines = DescribeSubmitShelfResult(sub);
	REQUIRE(sub_lines.Size() == 2);
	CHECK(sub_lines[1].State == "submitted");
	CHECK(sub_lines[1].Path == "change 42");
	CHECK(sub_lines[1].Detail.View().Contains("p31"));

	ShelfDescription multiline_desc;
	multiline_desc.Shelf = shelf;
	multiline_desc.Shelf.Description = "Line one\nLine two\r\nLine three";
	const Array<OutputLine> desc_lines = DescribeShelfLines(multiline_desc);
	REQUIRE(desc_lines.Size() == 4);
	CHECK(desc_lines[1].State == "description");
	CHECK(desc_lines[1].Detail == "Line one");
	CHECK(desc_lines[2].Detail == "Line two");
	CHECK(desc_lines[3].Detail == "Line three");
}
