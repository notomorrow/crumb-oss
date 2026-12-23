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
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/ShelfMessages.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class ChunkCache;
class Connection;
class Workspace;

struct PendingShelfResolve
{
	PendingChangeId ShelfChange = kDefaultPendingChange;
	ChangeId BaseChange = {};
	ChangeId TargetBase = {};
	ContentHash ContentId;
	uint64 Size = 0;
	FileType Type;
};

String MakeShelfResolveTextKey(StringView stream_path);

String FormatPendingShelfResolve(const PendingShelfResolve& resolve);

Result<Optional<PendingShelfResolve>> LoadPendingShelfResolve(Workspace& workspace, StringView stream_path);

struct ShelveOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	PendingChangeId Change = kDefaultPendingChange;
	String Description;
	bool bRevert = false;
	TransferOptions Transfer;
	ChunkCache* pCache = nullptr;
};

struct ShelveResult
{
	PendingChangeId Change = kDefaultPendingChange;
	bool bCreatedPendingChange = false;
	uint64 Time = 0;
	uint32 TotalShelfFiles = 0;
	uint64 TotalShelfBytes = 0;
	Array<ShelvedFileRecord> Files;
	Array<RevertedFile> Reverted;
	UploadStats Upload;
};

ClientResult<ShelveResult> ShelveFiles(Workspace& workspace, Connection& connection, const ShelveOptions& options);

struct ListShelvesOptions
{
	String UserName;
	String Stream;
	uint32 DescriptionLimit = 0;
};

ClientResult<Array<ShelfRecord>> ListShelves(Connection& connection, const ListShelvesOptions& options = {});

struct ShelfDescription
{
	ShelfRecord Shelf;
	Array<ShelvedFileRecord> Files;
};

ClientResult<ShelfDescription> DescribeShelf(
	Connection& connection,
	PendingChangeId change,
	Span<const String> patterns = {});

struct DeleteShelfResult
{
	bool bDeleted = false;
	uint32 FilesRemoved = 0;
	uint32 FilesRemaining = 0;
};

ClientResult<DeleteShelfResult> DeleteShelf(
	Connection& connection,
	PendingChangeId change,
	Span<const String> patterns = {});

struct UnshelveOptions
{
	PendingChangeId ShelfChange = kDefaultPendingChange;
	PendingChangeId TargetChange = kDefaultPendingChange;
	Span<const String> Paths;
	StringView CurrentFolder;
	bool bForce = false;
	TransferOptions Transfer;
	ChunkCache* pCache = nullptr;
};

struct UnshelveResult
{
	PendingChangeId ShelfChange = kDefaultPendingChange;
	PendingChangeId TargetChange = kDefaultPendingChange;
	Array<UnshelveFileResult> Files;
	DownloadStats Download;
};

ClientResult<UnshelveResult> UnshelveFiles(Workspace& workspace, Connection& connection, const UnshelveOptions& options);

struct SubmitShelfOptions
{
	PendingChangeId Change = kDefaultPendingChange;
	String Description;
	UUID SubmitKey = UUID::Invalid();
};

struct SubmitShelfClientResult
{
	ChangeId Change = {};
	PendingChangeId ShelfChange = kDefaultPendingChange;
	uint64 Time = 0;
	bool bAlreadyCommitted = false;
	Array<SubmittedFile> Files;
};

ClientResult<SubmitShelfClientResult> SubmitShelf(Connection& connection, const SubmitShelfOptions& options);

} // namespace CR
