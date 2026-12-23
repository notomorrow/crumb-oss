// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Crumb/Client/Workspace/FindMovedFiles.hpp>

using namespace CR;

namespace {

ContentHash MakeTestId(uint8 seed)
{
	ContentHash id;
	id.Bytes[0] = seed;

	return id;
}


void AddMissingFile(WorkspaceScan& scan, StringView path, uint64 size, uint8 id)
{
	WorkspaceFileStatus& file = scan.Files.EmplaceBack();
	file.StreamPath = path;
	file.State = EWorkspaceFileState::Missing;
	HaveRow have;
	have.Path = path;
	have.Change = ChangeId(3);
	have.Type = FileType::Default(EFileTypeBase::Binary);
	have.ContentId = MakeTestId(id);
	have.Size = size;
	file.Have = have;
}

void AddUntrackedFile(WorkspaceScan& scan, StringView path, uint64 size)
{
	WorkspaceFileStatus& file = scan.Files.EmplaceBack();
	file.StreamPath = path;
	file.LocalPath = path;
	file.State = EWorkspaceFileState::Untracked;
	file.bOnDisk = true;
	file.Size = size;
}


const WorkspaceFileStatus& StatusFor(const WorkspaceScan& scan, StringView path)
{
	for (const WorkspaceFileStatus& file : scan.Files)
	{
		if (file.StreamPath.View() == path)
		{
			return file;
		}
	}

	FAIL(doctest::String(Format("{} is not in the scan", path).CStr()));

	return scan.Files[0];
}

} // namespace

TEST_CASE("FindMovedFiles: pairs a missing file with an untracked file of the same content, and breaks ties by name")
{
	WorkspaceScan scan;
	AddMissingFile(scan, "Sample/GameSettings.cdf", 10, 1);
	AddUntrackedFile(scan, "Sample/Misc/GameSettings.cdf", 10);
	AddMissingFile(scan, "Edited.txt", 20, 2);
	AddUntrackedFile(scan, "Moved/Edited.txt", 20);
	AddMissingFile(scan, "Grown.txt", 30, 3);
	AddUntrackedFile(scan, "Moved/Grown.txt", 31);
	AddMissingFile(scan, "Gone.dat", 40, 4);
	AddUntrackedFile(scan, "One/Copy1.dat", 40);
	AddUntrackedFile(scan, "Two/Copy2.dat", 40);
	AddMissingFile(scan, "Old/a.png", 50, 5);
	AddMissingFile(scan, "Old/b.png", 50, 5);
	AddUntrackedFile(scan, "New/A.png", 50);
	AddUntrackedFile(scan, "New/b.png", 50);
	AddMissingFile(scan, "Empty.txt", 0, 0);
	AddUntrackedFile(scan, "Moved/Empty.txt", 0);

	Array<MoveCandidateHash> hashes = ListMoveCandidateHashes(scan);
	REQUIRE(hashes.Size() == 6);

	for (MoveCandidateHash& hash : hashes)
	{
		const StringView path = scan.Files[hash.FileIndex].StreamPath.View();
		CHECK(hash.Type == FileType::Default(EFileTypeBase::Binary));
		CHECK(path != "Moved/Grown.txt");
		CHECK(path != "Moved/Empty.txt");
		hash.bHashed = true;

		if (path == "Sample/Misc/GameSettings.cdf")
		{
			hash.Id = MakeTestId(1);
		}
		else if (path == "Moved/Edited.txt")
		{
			hash.Id = MakeTestId(9);
		}
		else if (path.EndsWith(".dat"))
		{
			hash.Id = MakeTestId(4);
		}
		else
		{
			hash.Id = MakeTestId(5);
		}
	}

	PairMovedFiles(scan, Span<const MoveCandidateHash>(hashes.Data(), hashes.Size()));

	CHECK(StatusFor(scan, "Sample/GameSettings.cdf").State == EWorkspaceFileState::Missing);
	CHECK(StatusFor(scan, "Sample/GameSettings.cdf").MoveTarget == "Sample/Misc/GameSettings.cdf");
	CHECK(StatusFor(scan, "Sample/Misc/GameSettings.cdf").State == EWorkspaceFileState::Untracked);
	CHECK(StatusFor(scan, "Sample/Misc/GameSettings.cdf").MoveSource == "Sample/GameSettings.cdf");

	for (const char* unpaired : {"Edited.txt", "Moved/Edited.txt", "Grown.txt", "Moved/Grown.txt", "Empty.txt", "Moved/Empty.txt", "Gone.dat", "One/Copy1.dat", "Two/Copy2.dat"})
	{
		CAPTURE(unpaired);
		CHECK(StatusFor(scan, unpaired).MoveSource.IsEmpty());
		CHECK(StatusFor(scan, unpaired).MoveTarget.IsEmpty());
	}

	CHECK(StatusFor(scan, "Old/a.png").MoveTarget == "New/A.png");
	CHECK(StatusFor(scan, "New/A.png").MoveSource == "Old/a.png");
	CHECK(StatusFor(scan, "Old/b.png").MoveTarget == "New/b.png");
	CHECK(StatusFor(scan, "New/b.png").MoveSource == "Old/b.png");
}

TEST_CASE("FindMovedFiles: leaves a match ambiguous by name too, or a file it couldn't read, unpaired")
{
	WorkspaceScan scan;
	AddMissingFile(scan, "Old/Tile.png", 64, 7);
	AddMissingFile(scan, "Older/Tile.png", 64, 7);
	AddUntrackedFile(scan, "New/Tile.png", 64);

	Array<MoveCandidateHash> hashes = ListMoveCandidateHashes(scan);
	REQUIRE(hashes.Size() == 1);
	hashes[0].Id = MakeTestId(7);
	hashes[0].bHashed = true;

	PairMovedFiles(scan, Span<const MoveCandidateHash>(hashes.Data(), hashes.Size()));
	CHECK(StatusFor(scan, "Old/Tile.png").MoveTarget.IsEmpty());
	CHECK(StatusFor(scan, "Older/Tile.png").MoveTarget.IsEmpty());
	CHECK(StatusFor(scan, "New/Tile.png").MoveSource.IsEmpty());

	WorkspaceScan unread;
	AddMissingFile(unread, "Old/Tile.png", 64, 7);
	AddUntrackedFile(unread, "New/Tile.png", 64);
	hashes = ListMoveCandidateHashes(unread);
	REQUIRE(hashes.Size() == 1);
	hashes[0].Id = MakeTestId(7);
	hashes[0].bHashed = false;
	PairMovedFiles(unread, Span<const MoveCandidateHash>(hashes.Data(), hashes.Size()));
	CHECK(StatusFor(unread, "New/Tile.png").MoveSource.IsEmpty());

	hashes[0].bHashed = true;
	PairMovedFiles(unread, Span<const MoveCandidateHash>(hashes.Data(), hashes.Size()));
	CHECK(StatusFor(unread, "New/Tile.png").MoveSource == "Old/Tile.png");
}
