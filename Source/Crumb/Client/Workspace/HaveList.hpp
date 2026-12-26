// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Database/Statement.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

struct HaveRow
{
	String Path;
	String FoldedPath;

	ChangeId Change{};
	ContentHash ContentId;

	uint64 Size = 0;
	uint64 StoredSize = 0;
	int64 WriteTime = 0;

	FileType Type;
	bool bOffBase = false;
};

struct OpenedRow
{
	String Path;
	String FoldedPath;

	EFileAction Action = EFileAction::Edit;
	ChangeId BaseChange{};
	FileType Type;
	PendingChangeId PendingChange{};

	String MoveSource;
	String MoveTarget;

	bool bNeedsResolve = false;
	bool bLocked = false;

	ChangeId HeadChange{};
};

OpenedRow ToOpenedRow(const OpenedRecord& record);

struct StateText
{
	String Key;
	String Value;
};

struct HaveListBatch
{
	Array<HaveRow> Upserts;
	Array<String> Removes;

	Optional<ChangeId> BaseChange;

	bool bClearOffBase = false;
	bool bReplaceOpened = false;

	Array<OpenedRow> OpenedUpserts;
	Array<String> OpenedRemoves;
	Array<StateText> TextSets;
	Array<String> TextClears;
};

class HaveList
{
public:
	using HaveVisitor = FunctionRef<Result<>(const HaveRow& row)>;

	HaveList() = default;
	HaveList(HaveList&&) noexcept = default;
	HaveList(const HaveList&) = delete;
	HaveList& operator=(const HaveList&) = delete;

	HaveList& operator=(HaveList&& other) noexcept;

	static Result<HaveList> Open(StringView path, bool create);

	CR_FORCEINLINE bool IsOpen() const
	{
		return mDatabase.IsOpen();
	}

	Result<ChangeId> GetBaseChange();
	Result<> SetBaseChange(ChangeId change);

	Result<> Apply(const HaveListBatch& batch);
	Result<> Upsert(Span<const HaveRow> rows);

	Result<> Remove(Span<const String> paths);

	Result<Optional<HaveRow>> Find(StringView path);
	Result<> ForEach(HaveVisitor visit, StringView folder = StringView());
	Result<> ForEachOffBaseOrAfter(ChangeId base, HaveVisitor visit);

	Result<bool> HasFiles(StringView path);

	Result<uint64> Count();

	Result<> ReplaceOpened(Span<const OpenedRow> rows);
	Result<> UpdateOpened(Span<const OpenedRow> upserts, Span<const String> removes);

	Result<Optional<OpenedRow>> FindOpened(StringView path);
	Result<Array<OpenedRow>> GetOpened();

	Result<Optional<String>> GetText(StringView key);
	Result<> SetText(StringView key, StringView value);
	Result<> ClearText(StringView key);

	CR_FORCEINLINE Database& GetDatabase()
	{
		return mDatabase;
	}

private:
	Database mDatabase;
	Statement mFindStatement;
	Statement mFindOpenedStatement;
};

} // namespace CR
