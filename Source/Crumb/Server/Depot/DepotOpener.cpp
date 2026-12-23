// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/DepotOpener.hpp>

#include <Core/Format.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR::DepotDetail {

FileType ResolveAddType(const TypeMap& type_map, StringView stream_root, StringView path, const FileType& type, bool from_user)
{
	if (from_user)
	{
		return type;
	}

	if (Result<DepotPath> depot_path = DepotPath::FromParts(stream_root, path); depot_path.has_value())
	{
		if (const Optional<FileType> mapped = type_map.Find(*depot_path); mapped.HasValue())
		{
			return *mapped;
		}
	}

	FileType guess = type;

	if (guess.Base == EFileTypeBase::Binary)
	{
		guess.Flags = guess.Flags | EFileTypeFlags::Exclusive;
	}

	return guess;
}

DepotResult<TypeMap> ReadTypeMap(Database& database)
{
	CR_TRY_ASSIGN(Statement select, database.Prepare("SELECT Pattern, Type FROM TypeMap ORDER BY Position"));
	TypeMap type_map;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, select.Step());

		if (!has_row)
		{
			return type_map;
		}

		if (Result<> added = type_map.AddRow(select.GetText(0), select.GetText(1)); !added.has_value())
		{
			return CR_MAKE_DEPOT_ERROR(Internal, "The stored type map is unreadable: {}", added.error().Message());
		}
	}
}

String DescribeOpened(const DepotOpenedFile& file)
{
	return Format("{} is already opened for {} in {}", file.Path, file.Action, file.Change);
}

DepotOpener::DepotOpener(
	DepotOpenedStatements& statements,
	const DepotWorkspace& workspace,
	ChangeId newest,
	DepotRefusals& refusals)
	: mStatements(statements), mWorkspace(workspace), mNewest(newest), mRefusals(refusals), mNow(Depot::NowSeconds())
{
}

DepotResult<Optional<ChangeId>> DepotOpener::CheckAddTarget(StringView path, StringView folded)
{
	CR_TRY_ASSIGN(const Optional<DepotFileRow> file, mStatements.FindFile(GetStream(), folded));
	ChangeId base = {};

	if (file.HasValue())
	{
		if (file->IsLive())
		{
			mRefusals.Add(EErrorCode::AlreadyExists, path, Format("{} exists at head, written the same ignoring case", path));

			return Optional<ChangeId>();
		}

		base = file->HeadChange;
	}

	for (size_t slash = folded.Find('/'); slash != kInvalidIndex; slash = folded.Find('/', slash + 1))
	{
		const String folder(folded.Substring(0, slash));

		if (mFreeFolders.Contains(folder))
		{
			continue;
		}

		CR_TRY_ASSIGN(const bool taken, mStatements.IsFileOrOpened(GetStream(), mWorkspace.Id, folder.View()));

		if (taken)
		{
			mRefusals.Add(EErrorCode::AlreadyExists, path, Format("{} would be below the file {}", path, path.Substring(0, slash)));

			return Optional<ChangeId>();
		}

		mFreeFolders.Insert(folder);
	}

	CR_TRY_ASSIGN(const bool has_below, mStatements.HasFileBelow(GetStream(), mWorkspace.Id, folded));

	if (has_below)
	{
		mRefusals.Add(EErrorCode::AlreadyExists, path, Format("{} is a folder of other files", path));

		return Optional<ChangeId>();
	}

	return Optional<ChangeId>(base);
}

DepotResult<Optional<DepotExistingFile>> DepotOpener::FindExisting(StringView path, StringView folded, ChangeId have_change)
{
	CR_TRY_ASSIGN(Optional<DepotFileRow> file, mStatements.FindFile(GetStream(), folded));

	if (!file.HasValue())
	{
		mRefusals.Add(EErrorCode::NotFound, path, Format("{} isn't in the stream", path));

		return Optional<DepotExistingFile>();
	}

	if (have_change == ChangeId{} || have_change > mNewest)
	{
		mRefusals.Add(
			EErrorCode::NotFound,
			path,
			Format("{} can't be opened at change {}, the newest being {}", path, have_change, mNewest));

		return Optional<DepotExistingFile>();
	}

	CR_TRY_ASSIGN(const Optional<DepotRevisionRow> revision, mStatements.FindRevisionAt(file->Id, have_change));

	if (!revision.HasValue() || IsRemovingAction(revision->Action))
	{
		mRefusals.Add(EErrorCode::NotFound, path, Format("{} isn't in the stream at change {}", path, have_change));

		return Optional<DepotExistingFile>();
	}

	DepotExistingFile existing;
	existing.File = std::move(*file);
	existing.Revision = *revision;

	return Optional<DepotExistingFile>(std::move(existing));
}

DepotResult<bool> DepotOpener::LockForOpen(
	const DepotFileRow& file,
	ChangeId base,
	const FileType& type,
	DepotOpenedFile& out_refused)
{
	CR_TRY_ASSIGN(const bool free, CheckLockFree(file.Id, out_refused));

	if (!free)
	{
		return false;
	}

	if (!type.HasFlag(EFileTypeFlags::Exclusive))
	{
		return true;
	}

	if (base != file.HeadChange || !file.IsLive())
	{
		out_refused.Refusal = EErrorCode::OutOfDate;
		out_refused.HeadChange = file.IsLive() ? file.HeadChange : ChangeId{};

		return false;
	}

	return TakeLock(file.Id, out_refused);
}

DepotResult<bool> DepotOpener::TakeLock(FileId file, DepotOpenedFile& out_refused)
{
	CR_TRY_ASSIGN(const Optional<DepotLockHolder> holder, mStatements.FindLock(file));

	if (holder.HasValue())
	{
		if (holder->Workspace == mWorkspace.Id)
		{
			return true;
		}

		out_refused.Refusal = EErrorCode::LockedByOther;
		SetLockFields(out_refused, *holder);

		return false;
	}

	CR_TRY(mStatements.InsertLock(file, mWorkspace.Id, mNow));

	return true;
}

DepotResult<bool> DepotOpener::CheckLockFree(FileId file, DepotOpenedFile& out_refused)
{
	CR_TRY_ASSIGN(const Optional<DepotLockHolder> holder, mStatements.FindLock(file));

	if (!holder.HasValue() || holder->Workspace == mWorkspace.Id)
	{
		return true;
	}

	out_refused.Refusal = EErrorCode::LockedByOther;
	SetLockFields(out_refused, *holder);

	return false;
}

} // namespace CR::DepotDetail
