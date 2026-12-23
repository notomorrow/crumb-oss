// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/HashSet.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Depot/TypeMap.hpp>
#include <Crumb/Server/Depot/DepotOpenedRows.hpp>
#include <Crumb/Server/Depot/DepotWorkspace.hpp>

namespace CR::DepotDetail {

struct DepotExistingFile
{
	DepotFileRow File;
	DepotRevisionRow Revision;
};

FileType ResolveAddType(const TypeMap& type_map, StringView stream_root, StringView path, const FileType& type, bool from_user);

DepotResult<TypeMap> ReadTypeMap(Database& database);

String DescribeOpened(const DepotOpenedFile& file);

class DepotOpener
{
public:
	DepotOpener(DepotOpenedStatements& statements, const DepotWorkspace& workspace, ChangeId newest, DepotRefusals& refusals);

	CR_FORCEINLINE StreamId GetStream() const
	{
		return mWorkspace.Settings.Stream;
	}

	DepotResult<Optional<ChangeId>> CheckAddTarget(StringView path, StringView folded);
	DepotResult<Optional<DepotExistingFile>> FindExisting(StringView path, StringView folded, ChangeId have_change);

	DepotResult<bool> LockForOpen(const DepotFileRow& file, ChangeId base, const FileType& type, DepotOpenedFile& out_refused);
	DepotResult<bool> TakeLock(FileId file, DepotOpenedFile& out_refused);
	DepotResult<bool> CheckLockFree(FileId file, DepotOpenedFile& out_refused);

private:
	DepotOpenedStatements& mStatements;
	const DepotWorkspace& mWorkspace;
	ChangeId mNewest = {};
	DepotRefusals& mRefusals;
	uint64 mNow = 0;
	HashSet<String> mFreeFolders;
};

} // namespace CR::DepotDetail
