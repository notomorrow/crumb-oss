// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Database/Statement.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>
#include <Crumb/Server/Depot/DepotFileFilter.hpp>
#include <Crumb/Server/Depot/DepotRevision.hpp>
#include <Crumb/Server/Depot/DepotStream.hpp>
#include <Crumb/Server/Depot/DepotWorkspace.hpp>

namespace CR::DepotDetail {

inline constexpr StringView kRevisionColumns =
	"f.Id, f.Path, r.Change, r.Number, r.Action, r.TypeBase, r.TypeFlags, r.KeepHead, r.Content, r.Size, f.FoldedPath";

inline constexpr int32 kRevisionFoldedPathColumn = 10;

String BuildFilesAtQuery(bool bounded = false, bool include_deleted = false);
String BuildExactFileAtQuery(bool include_deleted = false);
String BuildFilesBetweenQuery(bool bounded);
String BuildExactFileBetweenQuery();
String GetFilterFolderPrefix(const DepotFileFilter& filter);
String GetFolderPrefixEnd(StringView folder);
String BuildFilesChangedQuery();
ConstByteView HashBlob(const ContentHash& hash);
ContentHash ReadHashBlob(const Statement& statement, int32 column);

DepotResult<> BindFileType(Statement& statement, int32 first_index, const FileType& type);

FileType ReadFileType(const Statement& statement, int32 first_column);

DepotResult<> ValidateFileType(const FileType& type);

void ReadRevisionRow(const Statement& statement, DepotRevision& out_revision);

DepotResult<String> ValidateAndFoldPath(StringView path);

DepotResult<> ValidateName(StringView kind, StringView name);

DepotResult<> ValidateFilter(const DepotFileFilter& filter);

bool FilterTakes(const DepotFileFilter& filter, StringView folded_path);

class CompiledFileFilter
{
public:
	explicit CompiledFileFilter(const DepotFileFilter& filter);

	bool IsExactOnly() const
	{
		return mbHasPatterns && mWildcardPatterns.IsEmpty();
	}

	Array<StringView> GetSortedExactPaths() const;

	bool Takes(StringView folded_path) const;

private:
	const WorkspaceView* mpView = nullptr;
	bool mbHasPatterns = false;
	HashSet<StringView> mExactPaths;
	Array<const PathPattern*> mWildcardPatterns;
};

inline constexpr StringView kStreamSelect = "SELECT s.Id, s.Depot, d.Name, s.Name, s.Parent, s.CreatedChange, s.State "
											"FROM Streams s JOIN Depots d ON d.Id = s.Depot ";

DepotStream ReadStreamRow(const Statement& statement);

DepotResult<DepotStream> ReadStream(Database& database, StreamId stream);

inline constexpr StringView kWorkspaceSelect =
	"SELECT w.Id, w.Owner, w.Name, w.Host, w.Root, w.Stream, w.View, w.CreatedTime, w.UpdatedTime, u.Name, "
	"'//' || d.Name || '/' || s.Name FROM Workspaces w JOIN Users u ON u.Id = w.Owner "
	"JOIN Streams s ON s.Id = w.Stream JOIN Depots d ON d.Id = s.Depot ";

DepotWorkspace ReadWorkspaceRow(const Statement& statement);

DepotResult<DepotWorkspace> ReadWorkspace(Database& database, WorkspaceId workspace);

DepotResult<DepotWorkspace> ReadOwnedWorkspace(Database& database, WorkspaceId workspace, UserId user);

String JoinViewLines(Span<const String> lines);

Array<String> SplitViewLines(StringView text);

} // namespace CR::DepotDetail
