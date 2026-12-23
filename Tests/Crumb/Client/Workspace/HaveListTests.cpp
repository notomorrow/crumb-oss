// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Database/DatabaseSchema.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

#include <chrono>

using namespace CR;

namespace {

HaveRow MakeRow(StringView path, uint64 change)
{
	HaveRow row;
	row.Path = path;
	row.Change = static_cast<ChangeId>(change);
	row.ContentId = HashContent(TextBytes(path));
	row.Size = path.Size() * 10;
	row.WriteTime = static_cast<int64>(change) * 1000 + 7;
	row.Type = FileType::Default(change % 2 == 0 ? EFileTypeBase::Text : EFileTypeBase::Binary);

	return row;
}

OpenedRow MakeOpened(StringView path, EFileAction action, uint64 base, uint64 pending)
{
	OpenedRow row;
	row.Path = path;
	row.Action = action;
	row.BaseChange = static_cast<ChangeId>(base);
	row.Type = FileType::Default(EFileTypeBase::Text);
	row.PendingChange = static_cast<PendingChangeId>(pending);

	return row;
}

String VisitedPaths(HaveList& list, StringView folder = StringView())
{
	String joined;
	Result<> walked = list.ForEach(
		[&](const HaveRow& row) -> Result<> {
			joined.Append(joined.IsEmpty() ? "" : ",");
			joined.Append(row.Path.View());

			return {};
		},
		folder);

	return walked ? joined : String("<error>");
}

} // namespace

TEST_CASE("HaveList: rows are added, found in any case, ordered by folded path, removed and kept across a reopen")
{
	const TempPath folder("HaveListCrud", true);
	const String path = folder.Sub("State.db");

	{
		Result<HaveList> list = HaveList::Open(path.View(), true);
		REQUIRE(list.has_value());
		CHECK(*list->GetBaseChange() == ChangeId{});

		const HaveRow rows[] = {
			MakeRow("b.txt", 3),
			MakeRow("A/x.bin", 4),
			MakeRow("a.txt", 5),
			MakeRow("Z", 6),
			MakeRow("A/Sub/y.txt", 7),
			MakeRow("Ab/z.txt", 8),
		};
		REQUIRE(list->Upsert(Span<const HaveRow>(rows, std::size(rows))).has_value());
		CHECK(*list->Count() == 6);
		CHECK(VisitedPaths(*list) == "a.txt,A/Sub/y.txt,A/x.bin,Ab/z.txt,b.txt,Z");
		CHECK(VisitedPaths(*list, "a") == "A/Sub/y.txt,A/x.bin");
		CHECK(VisitedPaths(*list, "A/Sub/") == "A/Sub/y.txt");

		Result<Optional<HaveRow>> found = list->Find("a/X.BIN");
		REQUIRE(found.has_value());
		REQUIRE(found->HasValue());
		const HaveRow& row = **found;
		CHECK(row.Path == "A/x.bin");
		CHECK(row.FoldedPath == "a/x.bin");
		CHECK(row.Change == ChangeId{4});
		CHECK(row.ContentId == rows[1].ContentId);
		CHECK(row.Size == rows[1].Size);
		CHECK(row.WriteTime == rows[1].WriteTime);
		CHECK(row.Type == rows[1].Type);

		HaveRow renamed = MakeRow("a/X.bin", 9);
		REQUIRE(list->Upsert(Span<const HaveRow>(&renamed, 1)).has_value());
		CHECK(*list->Count() == 6);
		CHECK((*list->Find("A/x.bin"))->Path == "a/X.bin");

		const String removed[] = {"B.TXT", "Missing.txt"};
		REQUIRE(list->Remove(Span<const String>(removed, 2)).has_value());
		CHECK_FALSE(list->Find("b.txt")->HasValue());
		CHECK(*list->Count() == 5);

		REQUIRE(list->SetBaseChange(ChangeId{42}).has_value());

		HaveRow bad = MakeRow("Bad/../Path", 1);
		const HaveRow mixed[] = {MakeRow("Good.txt", 1), bad};
		CHECK_FALSE(list->Upsert(Span<const HaveRow>(mixed, 2)).has_value());
		CHECK_FALSE(list->Find("Good.txt")->HasValue());
	}

	Result<HaveList> reopened = HaveList::Open(path.View(), false);
	REQUIRE(reopened.has_value());
	CHECK(*reopened->GetBaseChange() == ChangeId{42});
	CHECK(*reopened->Count() == 5);
	CHECK(VisitedPaths(*reopened) == "a.txt,A/Sub/y.txt,a/X.bin,Ab/z.txt,Z");

	CHECK_FALSE(HaveList::Open(folder.Sub("Missing.db").View(), false).has_value());
}

TEST_CASE("HaveList: the opened copy is replaced whole or per file, and a batch writes everything at once")
{
	const TempPath folder("HaveListOpened", true);
	Result<HaveList> list = HaveList::Open(folder.Sub("State.db").View(), true);
	REQUIRE(list.has_value());

	const OpenedRow first[] = {
		MakeOpened("Source/B.cpp", EFileAction::Edit, 4, 1),
		MakeOpened("Source/A.cpp", EFileAction::Add, 0, 1),
	};
	REQUIRE(list->ReplaceOpened(Span<const OpenedRow>(first, 2)).has_value());
	Result<Array<OpenedRow>> opened = list->GetOpened();
	REQUIRE(opened.has_value());
	REQUIRE(opened->Size() == 2);
	CHECK((*opened)[0].Path == "Source/A.cpp");
	CHECK((*opened)[0].Action == EFileAction::Add);
	CHECK((*opened)[1].BaseChange == ChangeId{4});
	CHECK((*opened)[1].PendingChange == PendingChangeId{1});

	const OpenedRow second[] = {MakeOpened("Source/C.cpp", EFileAction::Delete, 5, 31)};
	REQUIRE(list->ReplaceOpened(Span<const OpenedRow>(second, 1)).has_value());
	CHECK(list->GetOpened()->Size() == 1);
	CHECK_FALSE(list->FindOpened("Source/A.cpp")->HasValue());

	const OpenedRow upserts[] = {MakeOpened("Source/D.cpp", EFileAction::MoveAdd, 0, 31)};
	const String removes[] = {"source/c.CPP"};
	REQUIRE(list->UpdateOpened(Span<const OpenedRow>(upserts, 1), Span<const String>(removes, 1)).has_value());
	Result<Optional<OpenedRow>> moved = list->FindOpened("SOURCE/d.cpp");
	REQUIRE(moved.has_value());
	REQUIRE(moved->HasValue());
	CHECK((*moved)->Action == EFileAction::MoveAdd);
	CHECK((*moved)->PendingChange == PendingChangeId{31});
	CHECK(list->GetOpened()->Size() == 1);

	HaveListBatch batch;
	batch.Upserts.PushBack(MakeRow("Source/D.cpp", 10));
	batch.Removes.PushBack("Source/Old.cpp");
	batch.BaseChange = ChangeId{10};
	batch.OpenedRemoves.PushBack("Source/D.cpp");
	REQUIRE(list->Apply(batch).has_value());
	CHECK(list->GetOpened()->IsEmpty());
	CHECK((*list->Find("Source/D.cpp"))->Change == ChangeId{10});
	CHECK(*list->GetBaseChange() == ChangeId{10});

	HaveListBatch failing;
	failing.Upserts.PushBack(MakeRow("Source/E.cpp", 11));
	failing.BaseChange = ChangeId{11};
	failing.bReplaceOpened = true;
	failing.OpenedUpserts.PushBack(MakeOpened("", EFileAction::Edit, 1, 1));
	CHECK_FALSE(list->Apply(failing).has_value());
	CHECK_FALSE(list->Find("Source/E.cpp")->HasValue());
	CHECK(*list->GetBaseChange() == ChangeId{10});
}

TEST_CASE("HaveList: a step 1 State.db is upgraded, keeping its rows and giving the new opened fields defaults")
{
	const TempPath folder("HaveListUpgrade", true);
	const String path = folder.Sub("State.db");

	{
		constexpr StringView kStepOne[] = {
			R"(CREATE TABLE Meta (Key TEXT PRIMARY KEY NOT NULL, Value INTEGER NOT NULL) WITHOUT ROWID;
INSERT INTO Meta (Key, Value) VALUES ('BaseChange', 7);
CREATE TABLE Have (FoldedPath TEXT PRIMARY KEY NOT NULL, Path TEXT NOT NULL, Change INTEGER NOT NULL,
	ContentId BLOB NOT NULL, Size INTEGER NOT NULL, WriteTime INTEGER NOT NULL, TypeBase INTEGER NOT NULL,
	TypeFlags INTEGER NOT NULL, KeepHead INTEGER NOT NULL) WITHOUT ROWID;
CREATE TABLE Opened (FoldedPath TEXT PRIMARY KEY NOT NULL, Path TEXT NOT NULL, Action INTEGER NOT NULL,
	BaseChange INTEGER NOT NULL, TypeBase INTEGER NOT NULL, TypeFlags INTEGER NOT NULL, KeepHead INTEGER NOT NULL,
	PendingChange INTEGER NOT NULL) WITHOUT ROWID;
INSERT INTO Opened VALUES ('source/a.cpp', 'Source/A.cpp', 1, 5, 0, 0, 0, 31);)",
		};
		Result<Database> database = Database::Open(path.View(), EDatabaseOpenFlags::Create);
		REQUIRE(database.has_value());
		REQUIRE(MigrateDatabase(*database, Span<const StringView>(kStepOne, 1)).has_value());
	}

	Result<HaveList> list = HaveList::Open(path.View(), false);
	REQUIRE(list.has_value());
	CHECK(*GetSchemaVersion(list->GetDatabase()) == 3);
	CHECK(*list->GetBaseChange() == ChangeId{7});
	Result<Optional<OpenedRow>> opened = list->FindOpened("source/A.cpp");
	REQUIRE(opened.has_value());
	REQUIRE(opened->HasValue());
	CHECK((*opened)->Path == "Source/A.cpp");
	CHECK((*opened)->Action == EFileAction::Edit);
	CHECK((*opened)->BaseChange == ChangeId{5});
	CHECK((*opened)->PendingChange == PendingChangeId{31});
	CHECK((*opened)->MoveSource.IsEmpty());
	CHECK((*opened)->MoveTarget.IsEmpty());
	CHECK_FALSE((*opened)->bNeedsResolve);
	CHECK_FALSE((*opened)->bLocked);
	CHECK((*opened)->HeadChange == ChangeId{});
	CHECK_FALSE(list->GetText("SubmitKey")->HasValue());
}

TEST_CASE("HaveList: the step 2 opened fields and text values are kept, and a batch sets and clears text")
{
	const TempPath folder("HaveListStepTwo", true);
	const String path = folder.Sub("State.db");

	{
		Result<HaveList> list = HaveList::Open(path.View(), true);
		REQUIRE(list.has_value());
		OpenedRecord record;
		record.StreamPath = "Content/New.level";
		record.Change = PendingChangeId{4};
		record.Action = EFileAction::MoveAdd;
		record.BaseChange = ChangeId{0};
		record.Type = FileType::Default(EFileTypeBase::Binary);
		record.MoveSource = "Content/Old.level";
		record.bLocked = true;
		record.bNeedsResolve = true;
		record.HeadChange = ChangeId{9};
		const OpenedRow row = ToOpenedRow(record);
		CHECK(row.FoldedPath == FoldPathCase("Content/New.level"));
		OpenedRow source = MakeOpened("Content/Old.level", EFileAction::MoveDelete, 3, 4);
		source.MoveTarget = "Content/New.level";

		HaveListBatch batch;
		batch.OpenedUpserts.PushBack(row);
		batch.OpenedUpserts.PushBack(source);
		batch.TextSets.PushBack({"SubmitKey", "abc"});
		batch.TextSets.PushBack({"Other", "x"});
		REQUIRE(list->Apply(batch).has_value());
	}

	Result<HaveList> list = HaveList::Open(path.View(), false);
	REQUIRE(list.has_value());
	Result<Optional<OpenedRow>> target = list->FindOpened("Content/New.level");
	REQUIRE(target.has_value());
	REQUIRE(target->HasValue());
	CHECK((*target)->Action == EFileAction::MoveAdd);
	CHECK((*target)->MoveSource == "Content/Old.level");
	CHECK((*target)->bLocked);
	CHECK((*target)->bNeedsResolve);
	CHECK((*target)->HeadChange == ChangeId{9});
	CHECK((*target)->PendingChange == PendingChangeId{4});
	CHECK((*list->FindOpened("Content/Old.level"))->MoveTarget == "Content/New.level");
	CHECK(**list->GetText("SubmitKey") == "abc");

	HaveListBatch clearing;
	clearing.TextClears.PushBack("SubmitKey");
	clearing.TextClears.PushBack("Absent");
	REQUIRE(list->Apply(clearing).has_value());
	CHECK_FALSE(list->GetText("SubmitKey")->HasValue());
	CHECK(**list->GetText("Other") == "x");
	REQUIRE(list->SetText("Other", "y").has_value());
	CHECK(**list->GetText("Other") == "y");
	REQUIRE(list->ClearText("Other").has_value());
	CHECK_FALSE(list->GetText("Other")->HasValue());
}

TEST_CASE("HaveList: 200,000 rows go in one batch and stream back in order")
{
	const TempPath folder("HaveListLarge", true);
	Result<HaveList> list = HaveList::Open(folder.Sub("State.db").View(), true);
	REQUIRE(list.has_value());

	constexpr size_t kRows = 200'000;
	Array<HaveRow> rows;
	rows.Reserve(kRows);

	for (size_t index = 0; index < kRows; ++index)
	{
		rows.PushBack(MakeRow(Format("Content/Folder{}/Asset{}.uasset", index % 500, index).View(), index % 1000 + 1));
	}

	using Clock = std::chrono::steady_clock;
	const Clock::time_point start = Clock::now();
	REQUIRE(list->Upsert(Span<const HaveRow>(rows.Data(), rows.Size())).has_value());
	const Clock::time_point inserted = Clock::now();

	size_t visited = 0;
	String previous;
	bool ordered = true;
	REQUIRE(list
	            ->ForEach([&](const HaveRow& row) -> Result<> {
					ordered = ordered && (visited == 0 || previous.View() < row.FoldedPath.View());
					previous = row.FoldedPath;
					++visited;

					return {};
				})
	            .has_value());
	const Clock::time_point walked = Clock::now();

	size_t found = 0;

	for (size_t index = 0; index < 10'000; ++index)
	{
		const size_t row = (index * 7919) % kRows;
		Result<Optional<HaveRow>> lookup = list->Find(rows[row].Path.View());
		found += lookup && lookup->HasValue() ? 1 : 0;
	}

	const Clock::time_point looked_up = Clock::now();

	Result<HaveList> reopened = HaveList::Open(folder.Sub("State.db").View(), false);
	REQUIRE(reopened.has_value());
	CHECK(*reopened->Count() == kRows);

	CHECK(visited == kRows);
	CHECK(ordered);
	CHECK(found == 10'000);

	const auto milliseconds = [](Clock::duration duration) {
		return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
	};

	MESSAGE(
		"200,000 have rows: upsert " << milliseconds(inserted - start) << " ms, ordered walk "
	                                 << milliseconds(walked - inserted) << " ms, 10,000 lookups "
	                                 << milliseconds(looked_up - walked) << " ms");
	CHECK(inserted - start < std::chrono::seconds(10));
}

TEST_CASE("HaveList: HasFiles finds have and opened rows at a path or under it")
{
	const TempPath folder("HaveListHasFiles", true);
	Result<HaveList> opened_list = HaveList::Open(folder.Sub("State.db").View(), true);
	REQUIRE(opened_list.has_value());
	HaveList& list = *opened_list;

	const HaveRow rows[] = {MakeRow("Build/Tools/Run.txt", 1), MakeRow("Out-old/A.txt", 1)};
	REQUIRE(list.Upsert(Span<const HaveRow>(rows, std::size(rows))).has_value());
	const OpenedRow opened[] = {MakeOpened("Intermediate/New.txt", EFileAction::Add, 0, 1)};
	REQUIRE(list.ReplaceOpened(Span<const OpenedRow>(opened, std::size(opened))).has_value());

	const auto has = [&](StringView path) {
		const Result<bool> found = list.HasFiles(path);
		REQUIRE(found.has_value());

		return *found;
	};

	CHECK(has("Build"));
	CHECK(has("build/TOOLS"));
	CHECK(has("Build/Tools/Run.txt"));
	CHECK(has("Intermediate"));
	CHECK(has("Intermediate/New.txt"));
	CHECK_FALSE(has("Build/Tool"));
	CHECK_FALSE(has("Build/Other"));
	CHECK_FALSE(has("Out"));
	CHECK_FALSE(has("Intermediate/New"));
}
