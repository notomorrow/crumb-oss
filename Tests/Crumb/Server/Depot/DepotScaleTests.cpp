// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

#include "DepotTestSupport.hpp"

#include <atomic>
#include <thread>

using namespace CR;
using namespace CR::DepotDetail;

namespace {


Array<String> MakeManyPaths(uint32 count)
{
	Array<String> paths;
	paths.Reserve(count);

	for (uint32 index = 0; index < count; ++index)
	{
		const uint32 number = static_cast<uint32>((static_cast<uint64>(index) * 7919) % count);
		paths.PushBack(Format("Content/Folder{:03}/File{:06}.dat", number % 100, number));
	}

	return paths;
}


DepotResult<ChangeId> SubmitMany(DepotFixture& fixture, Span<const String> paths, String& out_timings)
{
	Depot& depot = fixture.Store;
	Array<DepotAddFile> adds;
	adds.Reserve(paths.Size());

	for (const String& path : paths)
	{
		adds.PushBack(DepotAddFile{path, FileType::Default(EFileTypeBase::Binary)});
	}

	uint64 start = NowMonotonicMilliseconds();
	CR_TRY(depot.OpenForAdd(fixture.Workspace, fixture.Admin, adds));
	const uint64 opened = NowMonotonicMilliseconds() - start;

	Array<DepotSubmitFile> files;
	MakeAddFiles(paths, 1, ChangeId{}, files);

	for (DepotSubmitFile& file : files)
	{
		file.Type = FileType::Default(EFileTypeBase::Binary);
	}

	const DepotSubmitPlan plan = MakePlan(fixture.Workspace, fixture.Admin, files, "Many files");
	start = NowMonotonicMilliseconds();
	CR_TRY_ASSIGN(const DepotBeginResult begun, depot.BeginSubmit(plan));
	const uint64 begin_ms = NowMonotonicMilliseconds() - start;
	CR_TRY(UploadForPlan(depot, plan, begun));

	start = NowMonotonicMilliseconds();
	CR_TRY_ASSIGN(
		const DepotCommitResult committed,
		depot.CommitSubmit(plan.Workspace, plan.User, plan.SubmitKey, plan.Change));
	const uint64 commit_ms = NowMonotonicMilliseconds() - start;
	out_timings = Format("open {} ms, begin {} ms, commit {} ms", opened, begin_ms, commit_ms);

	return committed.Change;
}


String ExplainPlan(Database& database, StringView sql)
{
	Result<Statement> statement = database.Prepare(Format("EXPLAIN QUERY PLAN {}", sql).View());

	if (!statement.has_value())
	{
		return String(statement.error().Message());
	}

	String plan;

	while (statement->Step().value_or(false))
	{
		plan.Append(statement->GetText(3));
		plan.Append('\n');
	}

	return plan;
}

} // namespace

TEST_CASE("Depot: 100,000 files submitted in one change list in path order, quickly")
{
	constexpr uint32 kCount = 100'000;
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	const Array<String> paths = MakeManyPaths(kCount);

	String timings;
	DepotResult<ChangeId> change = SubmitMany(fixture, paths, timings);
	REQUIRE(change.has_value());
	CHECK(*change == ChangeId{1});
	MESSAGE("Submitting 100,000 files: ", doctest::String(timings.CStr()));

	uint64 start = NowMonotonicMilliseconds();
	uint32 count = 0;
	String last_folded;
	bool in_order = true;
	DepotResult<ChangeId> listed = depot.ForEachFileAt(fixture.Main, {}, DepotFileFilter{}, [&](const DepotRevision& revision) -> Result<> {
		String folded = FoldPathCase(revision.Path.View());
		in_order = in_order && (count == 0 || last_folded.View() < folded.View());
		last_folded = std::move(folded);
		++count;

		return {};
	});
	const uint64 head_ms = NowMonotonicMilliseconds() - start;
	REQUIRE(listed.has_value());
	CHECK(*listed == ChangeId{1});
	CHECK(count == kCount);
	CHECK(in_order);

	start = NowMonotonicMilliseconds();
	count = 0;
	REQUIRE(depot
	            .ForEachFileAt(
					fixture.Main,
					ChangeId{1},
					DepotFileFilter{},
					[&](const DepotRevision&) -> Result<> {
						++count;

						return {};
					})
	            .has_value());
	const uint64 at_ms = NowMonotonicMilliseconds() - start;
	CHECK(count == kCount);

	start = NowMonotonicMilliseconds();
	count = 0;
	REQUIRE(depot
	            .ForEachFileChanged(
					fixture.Main,
					ChangeId{0},
					ChangeId{1},
					DepotFileFilter{},
					[&](const DepotRevision&) -> Result<> {
						++count;

						return {};
					})
	            .has_value());
	const uint64 changed_ms = NowMonotonicMilliseconds() - start;
	CHECK(count == kCount);

	const String a_path = "Content/Folder042/File000042.dat";
	const String add_one[] = {"Content/Folder042/Extra.dat"};
	REQUIRE(AddAndSubmit(depot, fixture.Workspace, fixture.Admin, add_one, "One more").has_value());

	start = NowMonotonicMilliseconds();
	count = 0;
	REQUIRE(depot
	            .ForEachFileAt(
					fixture.Main,
					ChangeId{1},
					DepotFileFilter{},
					[&](const DepotRevision&) -> Result<> {
						++count;

						return {};
					})
	            .has_value());
	const uint64 old_ms = NowMonotonicMilliseconds() - start;
	CHECK(count == kCount);

	start = NowMonotonicMilliseconds();
	count = 0;
	REQUIRE(depot
	            .ForEachFileChanged(
					fixture.Main,
					ChangeId{1},
					ChangeId{2},
					DepotFileFilter{},
					[&](const DepotRevision&) -> Result<> {
						++count;

						return {};
					})
	            .has_value());
	const uint64 small_diff_ms = NowMonotonicMilliseconds() - start;
	CHECK(count == 1);

	start = NowMonotonicMilliseconds();
	DepotResult<DepotRevision> resolved = depot.ResolveRevision(fixture.Main, a_path.View(), RevisionHead{});
	const uint64 resolve_ms = NowMonotonicMilliseconds() - start;
	REQUIRE(resolved.has_value());
	CHECK(resolved->Change == ChangeId{1});

	// 1,024 unsorted exact paths spread across all 100 folders must use point lookups instead of a full-depot scan.
	Array<PathPattern> exact_batch;
	exact_batch.Reserve(1024);

	for (uint32 index = 0; index < 1024; ++index)
	{
		exact_batch.PushBack(*PathPattern::Parse(paths[index].View()));
	}

	DepotFileFilter exact_filter;
	exact_filter.Patterns = exact_batch;
	start = NowMonotonicMilliseconds();
	count = 0;
	last_folded.Clear();
	in_order = true;
	REQUIRE(depot
	            .ForEachFileAt(
					fixture.Main,
					{},
					exact_filter,
					[&](const DepotRevision& revision) -> Result<> {
						String folded = FoldPathCase(revision.Path.View());
						in_order = in_order && (count == 0 || last_folded.View() < folded.View());
						last_folded = std::move(folded);
						++count;

						return {};
					})
	            .has_value());
	const uint64 exact_batch_ms = NowMonotonicMilliseconds() - start;
	CHECK(count == 1024);
	CHECK(in_order);
	CHECK(exact_batch_ms < 500);

	MESSAGE(
		"Listing 100,000 files: head ",
		head_ms,
		" ms, at change 1 ",
		at_ms,
		" ms, at change 1 under a newer change ",
		old_ms,
		" ms, changed since 0 ",
		changed_ms,
		" ms, one-file diff ",
		small_diff_ms,
		" ms, resolve ",
		resolve_ms,
		" ms, 1024 exact paths ",
		exact_batch_ms,
		" ms");
	CHECK(head_ms < 5000);
}

TEST_CASE("Depot: listing queries use the indexes")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	DatabasePool::ReaderAccess reader = fixture.Store.GetPool().AcquireReader();

	const String files_at = ExplainPlan(reader.Get(), BuildFilesAtQuery().View());
	MESSAGE("Files at a change:\n", doctest::String(files_at.CStr()));
	CHECK(files_at.View().Contains("SEARCH f USING INDEX sqlite_autoindex_Files_1 (Stream=? AND FoldedPath>?)"));
	CHECK(files_at.View().Contains("SEARCH r USING PRIMARY KEY (File=? AND Change=?)"));
	CHECK(files_at.View().Contains("SEARCH r2 USING PRIMARY KEY (File=? AND Change<?)"));
	CHECK_FALSE(files_at.View().Contains("TEMP B-TREE"));
	CHECK_FALSE(files_at.View().Contains("SCAN"));

	const String exact_at = ExplainPlan(reader.Get(), BuildExactFileAtQuery().View());
	MESSAGE("Exact file at a change:\n", doctest::String(exact_at.CStr()));
	CHECK(exact_at.View().Contains("SEARCH f USING INDEX sqlite_autoindex_Files_1 (Stream=? AND FoldedPath=?)"));
	CHECK(exact_at.View().Contains("SEARCH r USING PRIMARY KEY (File=? AND Change=?)"));
	CHECK_FALSE(exact_at.View().Contains("TEMP B-TREE"));
	CHECK_FALSE(exact_at.View().Contains("SCAN"));

	const String exact_between = ExplainPlan(reader.Get(), BuildExactFileBetweenQuery().View());
	MESSAGE("Exact file between changes:\n", doctest::String(exact_between.CStr()));
	CHECK(exact_between.View().Contains("SEARCH f USING INDEX sqlite_autoindex_Files_1 (Stream=? AND FoldedPath=?)"));
	CHECK_FALSE(exact_between.View().Contains("TEMP B-TREE"));
	CHECK_FALSE(exact_between.View().Contains("SCAN"));

	const String changed = ExplainPlan(reader.Get(), BuildFilesChangedQuery().View());
	MESSAGE("Files changed between changes:\n", doctest::String(changed.CStr()));
	CHECK(changed.View().Contains("RevisionsByChange"));
	CHECK_FALSE(changed.View().Contains("TEMP B-TREE"));
	CHECK_FALSE(changed.View().Contains("SCAN"));
}

TEST_CASE("Depot: readers during a commit see the state before it or after it, never between")
{
	constexpr uint32 kCount = 20'000;
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	const Array<String> paths = MakeManyPaths(kCount);

	std::atomic<bool> done{false};
	std::atomic<uint32> torn{0};
	std::atomic<uint32> errors{0};
	std::atomic<uint32> saw_before{0};
	std::atomic<uint32> saw_after{0};

	std::thread reader_thread([&]() {
		while (!done.load())
		{
			{
				DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
				Result<Statement> statement = reader->Prepare(
					"SELECT (SELECT COUNT(*) FROM Files), (SELECT COUNT(*) FROM Revisions), "
					"(SELECT COUNT(*) FROM Opened), (SELECT NextChange FROM Server)");

				if (!statement.has_value() || !statement->Step().value_or(false))
				{
					errors.fetch_add(1);

					continue;
				}

				const int64 files = statement->GetInt64(0);
				const int64 revisions = statement->GetInt64(1);
				const int64 opened = statement->GetInt64(2);
				const int64 next_change = statement->GetInt64(3);
				const bool before = files == 0 && revisions == 0 && next_change == 1;
				const bool after = files == kCount && revisions == kCount && opened == 0 && next_change == 2;

				if (before)
				{
					saw_before.fetch_add(1);
				}
				else if (after)
				{
					saw_after.fetch_add(1);
				}
				else
				{
					torn.fetch_add(1);
				}
			}

			DepotResult<ChangeId> latest = depot.GetLatestChange();
			uint32 listed = 0;
			DepotResult<ChangeId> state = latest.has_value() ? depot.ForEachFileAt(
																   fixture.Main,
																   *latest,
																   DepotFileFilter{},
																   [&](const DepotRevision&) -> Result<> {
																	   ++listed;

																	   return {};
																   })
			                                                 : DepotResult<ChangeId>(latest.error());

			if (!state.has_value())
			{
				errors.fetch_add(1);
			}
			else if (listed != (*state == ChangeId{0} ? 0 : kCount))
			{
				torn.fetch_add(1);
			}
		}
	});

	String timings;
	DepotResult<ChangeId> change = SubmitMany(fixture, paths, timings);

	while (saw_after.load() == 0 && errors.load() == 0 && torn.load() == 0)
	{
		std::this_thread::yield();
	}

	done.store(true);
	reader_thread.join();

	REQUIRE(change.has_value());
	MESSAGE("Submitting 20,000 files beside a reader: ", doctest::String(timings.CStr()));
	CHECK(errors.load() == 0);
	CHECK(torn.load() == 0);
	CHECK(saw_before.load() > 0);
	CHECK(saw_after.load() > 0);
}
