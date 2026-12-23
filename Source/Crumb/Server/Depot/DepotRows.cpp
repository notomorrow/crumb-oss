// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/DepotRows.hpp>

#include <Core/Format.hpp>
#include <Core/Memory/Memory.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <algorithm>

namespace CR::DepotDetail {

String BuildFilesAtQuery(bool bounded, bool include_deleted)
{
	return Format(
		"SELECT {} FROM Files f CROSS JOIN Revisions r "
		"WHERE f.Stream = ?1 AND f.FoldedPath > ?3 {}AND r.File = f.Id "
		"AND r.Change = (CASE WHEN f.HeadChange <= ?2 THEN f.HeadChange ELSE "
		"(SELECT r2.Change FROM Revisions r2 WHERE r2.File = f.Id AND r2.Change <= ?2 ORDER BY r2.Change DESC LIMIT 1) "
		"END) {}"
		"ORDER BY f.FoldedPath LIMIT ?4",
		kRevisionColumns,
		bounded ? "AND f.FoldedPath < ?5 " : "",
		include_deleted ? "" : "AND r.Action NOT IN (2, 4) ");
}

String BuildExactFileAtQuery(bool include_deleted)
{
	return Format(
		"SELECT {} FROM Files f CROSS JOIN Revisions r "
		"WHERE f.Stream = ?1 AND f.FoldedPath = ?3 AND r.File = f.Id "
		"AND r.Change = (CASE WHEN f.HeadChange <= ?2 THEN f.HeadChange ELSE "
		"(SELECT r2.Change FROM Revisions r2 WHERE r2.File = f.Id AND r2.Change <= ?2 ORDER BY r2.Change DESC LIMIT 1) "
		"END){}",
		kRevisionColumns,
		include_deleted ? "" : " AND r.Action NOT IN (2, 4)");
}

String BuildFilesBetweenQuery(bool bounded)
{
	return Format(
		"SELECT {} FROM Files f LEFT JOIN Revisions r ON r.File = f.Id AND r.Change = "
		"(SELECT r2.Change FROM Revisions r2 WHERE r2.File = f.Id AND r2.Change <= ?5 ORDER BY r2.Change DESC LIMIT 1) "
		"WHERE f.Stream = ?1 AND f.FoldedPath > ?2 {}AND f.HeadChange > ?3 "
		"AND EXISTS (SELECT 1 FROM Revisions r3 WHERE r3.File = f.Id AND r3.Change > ?3 AND r3.Change <= ?4) "
		"ORDER BY f.FoldedPath LIMIT ?6",
		kRevisionColumns,
		bounded ? "AND f.FoldedPath < ?7 " : "");
}

String BuildExactFileBetweenQuery()
{
	return Format(
		"SELECT {} FROM Files f LEFT JOIN Revisions r ON r.File = f.Id AND r.Change = "
		"(SELECT r2.Change FROM Revisions r2 WHERE r2.File = f.Id AND r2.Change <= ?5 ORDER BY r2.Change DESC LIMIT 1) "
		"WHERE f.Stream = ?1 AND f.FoldedPath = ?2 AND f.HeadChange > ?3 "
		"AND EXISTS (SELECT 1 FROM Revisions r3 WHERE r3.File = f.Id AND r3.Change > ?3 AND r3.Change <= ?4)",
		kRevisionColumns);
}

String GetFilterFolderPrefix(const DepotFileFilter& filter)
{
	if (filter.Patterns.IsEmpty())
	{
		return String();
	}

	String common;

	for (size_t index = 0; index < filter.Patterns.Size(); ++index)
	{
		const String folded = FoldPathCase(filter.Patterns[index].View());
		StringView literal = folded.View();
		const size_t star = literal.Find('*');
		const size_t ellipsis = literal.Find(StringView("..."));
		const size_t wildcard = star < ellipsis ? star : ellipsis;

		if (wildcard != kInvalidIndex)
		{
			literal = literal.Substring(0, wildcard);
		}

		const size_t slash = literal.FindLast('/');
		literal = slash == kInvalidIndex ? StringView() : literal.Substring(0, slash + 1);

		if (index == 0)
		{
			common = literal;

			continue;
		}

		size_t shared = 0;

		while (shared < common.Size() && shared < literal.Size() && common.View()[shared] == literal[shared])
		{
			++shared;
		}

		const StringView kept = common.View().Substring(0, shared);
		const size_t kept_slash = kept.FindLast('/');
		common = kept_slash == kInvalidIndex ? StringView() : kept.Substring(0, kept_slash + 1);
	}

	return common;
}

String GetFolderPrefixEnd(StringView folder)
{
	return Format("{}{}", folder.Substring(0, folder.Size() - 1), static_cast<char>('/' + 1));
}

String BuildFilesChangedQuery()
{
	return Format(
		"SELECT {} FROM Revisions r INDEXED BY RevisionsByChange CROSS JOIN Files f "
		"WHERE f.Id = r.File AND r.Change > ?2 AND r.Change <= ?3 AND (r.Change, r.File) > (?4, ?5) AND f.Stream = ?1 "
		"AND NOT EXISTS (SELECT 1 FROM Revisions r2 WHERE r2.File = r.File AND r2.Change > r.Change "
		"AND r2.Change <= ?3) "
		"ORDER BY r.Change, r.File LIMIT ?6",
		kRevisionColumns);
}

ConstByteView HashBlob(const ContentHash& hash)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(hash.Bytes), ContentHash::kSize);
}

ContentHash ReadHashBlob(const Statement& statement, int32 column)
{
	ContentHash hash;

	if (statement.IsColumnNull(column))
	{
		return hash;
	}

	const ConstByteView blob = statement.GetBlob(column);

	if (blob.Size() == ContentHash::kSize)
	{
		Memory::Copy(reinterpret_cast<std::byte*>(hash.Bytes), blob.Data(), ContentHash::kSize);
	}

	return hash;
}

DepotResult<> BindFileType(Statement& statement, int32 first_index, const FileType& type)
{
	CR_TRY(statement.BindInt64(first_index, static_cast<int64>(type.Base)));
	CR_TRY(statement.BindInt64(first_index + 1, static_cast<int64>(type.Flags)));
	CR_TRY(statement.BindInt64(first_index + 2, static_cast<int64>(type.KeepHead)));

	return {};
}

FileType ReadFileType(const Statement& statement, int32 first_column)
{
	FileType type;
	type.Base = static_cast<EFileTypeBase>(statement.GetInt64(first_column));
	type.Flags = static_cast<EFileTypeFlags>(statement.GetInt64(first_column + 1));
	type.KeepHead = static_cast<uint32>(statement.GetInt64(first_column + 2));

	return type;
}

DepotResult<> ValidateFileType(const FileType& type)
{
	if (type.Base != EFileTypeBase::Text && type.Base != EFileTypeBase::Binary)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The file type base {} is unknown", static_cast<uint32>(type.Base));
	}

	if ((type.Flags & ~kAllFileTypeFlags) != EFileTypeFlags::None)
	{
		return CR_MAKE_DEPOT_ERROR(
			InvalidArgument,
			"The file type flags {:#x} hold unknown bits",
			static_cast<uint32>(type.Flags));
	}

	if (type.KeepHead > kMaxKeepHead)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "KeepHead={} is more than {}", type.KeepHead, kMaxKeepHead);
	}

	return {};
}

void ReadRevisionRow(const Statement& statement, DepotRevision& out_revision)
{
	out_revision.File = statement.GetId<FileId>(0);
	out_revision.Path = statement.GetText(1);
	out_revision.Change = statement.GetId<ChangeId>(2);
	out_revision.Number = static_cast<uint32>(statement.GetInt64(3));
	out_revision.Action = static_cast<EFileAction>(statement.GetInt64(4));
	out_revision.Type = ReadFileType(statement, 5);
	out_revision.Content = ReadHashBlob(statement, 8);
	out_revision.Size = statement.GetUInt64(9);
}

DepotResult<String> ValidateAndFoldPath(StringView path)
{
	if (Result<> valid = ValidateStreamPath(path); !valid.has_value())
	{
		return DepotError(EErrorCode::InvalidArgument, String(valid.error().Message()));
	}

	return FoldPathCase(path);
}

DepotResult<> ValidateName(StringView kind, StringView name)
{
	if (Result<> valid = ValidatePathSegment(name); !valid.has_value())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The {} name '{}' is refused: {}", kind, name, valid.error().Message());
	}

	return {};
}

DepotResult<> ValidateFilter(const DepotFileFilter& filter)
{
	for (const PathPattern& pattern : filter.Patterns)
	{
		if (pattern.IsDepotPattern())
		{
			return CR_MAKE_DEPOT_ERROR(
				InvalidArgument,
				"The pattern '{}' names depot paths where stream paths were expected",
				pattern.View());
		}
	}

	return {};
}

bool FilterTakes(const DepotFileFilter& filter, StringView folded_path)
{
	if (filter.pView != nullptr && !filter.pView->IncludesFolded(folded_path))
	{
		return false;
	}

	if (filter.Patterns.IsEmpty())
	{
		return true;
	}

	for (const PathPattern& pattern : filter.Patterns)
	{
		if (pattern.MatchesFolded(folded_path))
		{
			return true;
		}
	}

	return false;
}

CompiledFileFilter::CompiledFileFilter(const DepotFileFilter& filter)
	: mpView(filter.pView), mbHasPatterns(!filter.Patterns.IsEmpty())
{
	if (!mbHasPatterns)
	{
		return;
	}

	for (const PathPattern& pattern : filter.Patterns)
	{
		if (pattern.IsExact())
		{
			mExactPaths.Insert(pattern.FoldedExactPath());
		}
		else
		{
			mWildcardPatterns.PushBack(&pattern);
		}
	}
}

Array<StringView> CompiledFileFilter::GetSortedExactPaths() const
{
	Array<StringView> paths;
	paths.Reserve(mExactPaths.Size());

	for (const StringView path : mExactPaths)
	{
		if (mpView == nullptr || mpView->IncludesFolded(path))
		{
			paths.PushBack(path);
		}
	}

	std::sort(paths.begin(), paths.end());

	return paths;
}

bool CompiledFileFilter::Takes(StringView folded_path) const
{
	if (mpView != nullptr && !mpView->IncludesFolded(folded_path))
	{
		return false;
	}

	if (!mbHasPatterns)
	{
		return true;
	}

	if (!mExactPaths.IsEmpty() && mExactPaths.Contains(folded_path))
	{
		return true;
	}

	for (const PathPattern* pattern : mWildcardPatterns)
	{
		if (pattern->MatchesFolded(folded_path))
		{
			return true;
		}
	}

	return false;
}

DepotStream ReadStreamRow(const Statement& statement)
{
	DepotStream record;
	record.Id = statement.GetId<StreamId>(0);
	record.Depot = statement.GetId<DepotId>(1);
	record.Name = statement.GetText(3);
	record.Root = Format("//{}/{}", statement.GetText(2), statement.GetText(3));
	record.Parent = statement.IsColumnNull(4) ? StreamId{} : statement.GetId<StreamId>(4);
	record.CreatedChange = statement.GetId<ChangeId>(5);
	record.State = static_cast<EStreamState>(statement.GetInt64(6));

	return record;
}

DepotResult<DepotStream> ReadStream(Database& database, StreamId stream)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare(Format("{}WHERE s.Id = ?1", kStreamSelect).View()));
	CR_TRY(statement.BindId(1, stream));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no stream {}", stream);
	}

	return ReadStreamRow(statement);
}

DepotWorkspace ReadWorkspaceRow(const Statement& statement)
{
	DepotWorkspace record;
	record.Id = statement.GetId<WorkspaceId>(0);
	record.Owner = statement.GetId<UserId>(1);
	record.Settings.Name = statement.GetText(2);
	record.Settings.Host = statement.GetText(3);
	record.Settings.Root = statement.GetText(4);
	record.Settings.Stream = statement.GetId<StreamId>(5);
	record.Settings.View = SplitViewLines(statement.GetText(6));
	record.CreatedTime = statement.GetUInt64(7);
	record.UpdatedTime = statement.GetUInt64(8);
	record.OwnerName = statement.GetText(9);
	record.StreamRoot = statement.GetText(10);

	return record;
}

DepotResult<DepotWorkspace> ReadWorkspace(Database& database, WorkspaceId workspace)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare(Format("{}WHERE w.Id = ?1", kWorkspaceSelect).View()));
	CR_TRY(statement.BindId(1, workspace));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no workspace {}", workspace);
	}

	return ReadWorkspaceRow(statement);
}

DepotResult<DepotWorkspace> ReadOwnedWorkspace(Database& database, WorkspaceId workspace, UserId user)
{
	CR_TRY_ASSIGN(DepotWorkspace record, ReadWorkspace(database, workspace));

	if (record.Owner != user)
	{
		return CR_MAKE_DEPOT_ERROR(
			PermissionDenied,
			"The workspace {} belongs to another user",
			record.Settings.Name);
	}

	return record;
}

String JoinViewLines(Span<const String> lines)
{
	String text;

	for (size_t index = 0; index < lines.Size(); ++index)
	{
		if (index > 0)
		{
			text.Append('\n');
		}

		text.Append(lines[index].View());
	}

	return text;
}

Array<String> SplitViewLines(StringView text)
{
	Array<String> lines;
	size_t start = 0;

	while (start < text.Size())
	{
		size_t end = text.Find('\n', start);

		if (end == kInvalidIndex)
		{
			end = text.Size();
		}

		lines.EmplaceBack(text.Substring(start, end - start));
		start = end + 1;
	}

	return lines;
}

} // namespace CR::DepotDetail
