// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class Workspace;

struct LogOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	ChangeId UpTo = kHeadChange;
	uint32 MaxChanges = 0;
	uint32 DescriptionLimit = 0;
	String UserName;
	String WorkspaceName;
	String DescriptionFilter;
	uint64 AfterTime = 0;
	uint64 BeforeTime = 0;
};

ClientResult<Array<ChangeRecord>> GetLog(Workspace& workspace, Connection& connection, const LogOptions& options);

struct ChangeDescription
{
	ChangeRecord Change;
	Array<FileRecord> Files;
};

ClientResult<ChangeDescription> DescribeChange(Connection& connection, ChangeId change);

ClientResult<ChangeRecord> UpdateChangeDescription(
	Connection& connection,
	ChangeId change,
	StringView description);

struct FileLogOptions
{
	String StreamPath;
	String Stream;
	ChangeId UpTo = kHeadChange;
	uint32 MaxRevisions = 0;
	uint32 DescriptionLimit = 0;
};

struct FileLogEntry
{
	String StreamPath;
	RevisionRecord Revision;
};

ClientResult<Array<FileLogEntry>> GetFileLog(
	Workspace& workspace,
	Connection& connection,
	const FileLogOptions& options);

struct AnnotatedLine
{
	uint32 LineNumber = 0;
	ChangeId Change = {};
	String UserName;
	uint64 Time = 0;
	String Summary;
	String Text;
};

struct AnnotateResult
{
	String StreamPath;
	ChangeId AtChange = {};
	bool bBinary = false;
	Array<AnnotatedLine> Lines;
};

ClientResult<AnnotateResult> AnnotateFile(
	Workspace& workspace,
	Connection& connection,
	StringView path,
	StringView current_folder = {},
	ChangeId up_to = kHeadChange);

struct UndoOptions
{
	ChangeId Change = {};
	Span<const String> Paths;
	StringView CurrentFolder;
	PendingChangeId TargetChange = kDefaultPendingChange;
	TransferOptions Transfer;
};

struct UndoFileResult
{
	String StreamPath;
	String Action;
	String Detail;
	bool bOpened = false;
};

struct UndoResult
{
	ChangeId UndoneChange = {};
	Array<UndoFileResult> Files;
};

ClientResult<UndoResult> UndoChange(
	Workspace& workspace,
	Connection& connection,
	const UndoOptions& options);

struct StreamFilesOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	ChangeId Change = kHeadChange;
	String Stream;
	bool bIncludeDeleted = false;
};

struct StreamFiles
{
	ChangeId Change = {};
	Array<FileRecord> Files;
};

ClientResult<StreamFiles> ListStreamFiles(Workspace& workspace, Connection& connection, const StreamFilesOptions& options);

Result<ChangeId> ParseChangeNumber(StringView text);

} // namespace CR
