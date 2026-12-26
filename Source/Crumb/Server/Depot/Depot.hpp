// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Time.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Database/DatabasePool.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Depot/Permissions.hpp>
#include <Crumb/Common/Depot/RevisionSpec.hpp>
#include <Crumb/Common/Depot/TypeMap.hpp>
#include <Crumb/Server/Depot/DepotChange.hpp>
#include <Crumb/Server/Depot/DepotChunk.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>
#include <Crumb/Server/Depot/DepotFileFilter.hpp>
#include <Crumb/Server/Depot/DepotLock.hpp>
#include <Crumb/Server/Depot/DepotOpenedFile.hpp>
#include <Crumb/Server/Depot/DepotPancake.hpp>
#include <Crumb/Server/Depot/DepotPendingChange.hpp>
#include <Crumb/Server/Depot/DepotRevision.hpp>
#include <Crumb/Server/Depot/DepotShelf.hpp>
#include <Crumb/Server/Depot/DepotStream.hpp>
#include <Crumb/Server/Depot/DepotSubmitRequest.hpp>
#include <Crumb/Server/Depot/DepotUser.hpp>
#include <Crumb/Server/Depot/DepotWorkspace.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(EDepotFileOrder, uint8, ByChange = 0, ByFoldedPath = 1);

struct DepotScheduleResolveEntry
{
	String Path;
	ChangeId HaveChange = {};
};

struct DepotVerifiedContent
{
	const ChunkedContent* pContent = nullptr;
	bool bMatches = false;
};

struct DepotInitInfo
{
	UUID ServerId = UUID::Invalid();
	UserId Admin = {};
};

struct DepotChangeFilter
{
	StringView UserName;
	StringView WorkspaceName;
	StringView DescriptionFilter;
	uint64 AfterTime = 0;
	uint64 BeforeTime = 0;
};

class Depot
{
public:
	static constexpr StringView kMetaFolder = "Meta";
	static constexpr StringView kDatabaseName = "Crumb.db";

	static constexpr uint32 kDefaultReaderCount = 8;
	static constexpr size_t kTokenBytes = 32;

	static constexpr PendingChangeId kDefaultPendingChange = PendingChangeId{0};
	static constexpr ChangeId kNewestChange = ChangeId(~uint64(0));

	static constexpr uint32 kListPageSize = 2048;
	static constexpr uint32 kAllRows = 0;

	static constexpr int64 kAdministratorLevel = static_cast<int64>(EPermissionLevel::Admin);

public:
	static uint64 NowSeconds()
	{
		return NowMilliseconds() / 1000;
	}

	Depot() = default;
	Depot(const Depot&) = delete;
	Depot& operator=(const Depot&) = delete;
	~Depot();

	DepotResult<DepotInitInfo> Init(
		StringView root,
		StringView admin_name,
		StringView admin_password_hash,
		uint32 reader_count = kDefaultReaderCount);

	DepotResult<> Open(StringView root, uint32 reader_count = kDefaultReaderCount);

	void Close();

	CR_FORCEINLINE bool IsOpen() const
	{
		return mPool.IsOpen();
	}

	CR_FORCEINLINE const UUID& GetServerId() const
	{
		return mServerId;
	}

	CR_FORCEINLINE DatabasePool& GetPool()
	{
		return mPool;
	}

	// ----------------------------------
	// Users and tokens
	// ----------------------------------

	DepotResult<UserId> CreateUser(StringView name, StringView password_hash);
	DepotResult<DepotUser> FindUser(StringView name);
	DepotResult<DepotUser> GetUser(UserId user);

	DepotResult<IssuedToken> IssueToken(UserId user, uint64 expiry_time);

	DepotResult<UserId> ValidateToken(StringView token);

	DepotResult<UserId> ValidateTokenHash(const ContentHash& token_hash);

	DepotResult<bool> RevokeToken(StringView token);
	DepotResult<uint64> RevokeUserTokens(UserId user);

	DepotResult<uint64> RemoveExpiredTokens();

	DepotResult<> SetUserState(UserId user, EUserState state);

	DepotResult<> DisableUser(UserId user);

	DepotResult<bool> IsAdministrator(UserId user);

	// ----------------------------------
	// Depot and streams
	// ----------------------------------

	DepotResult<DepotRecord> CreateDepot(StringView name);
	DepotResult<Array<DepotRecord>> ListDepots();

	DepotResult<DepotStream> FindStream(StringView root);
	DepotResult<DepotStream> GetStream(StreamId stream);

	DepotResult<Array<DepotStream>> ListStreams(Optional<DepotId> depot = {});

	DepotResult<DepotCreatedStream> CreateStream(
		UserId user,
		StringView root,
		StringView parent_root,
		Optional<ChangeId> at_change,
		StringView description);

	DepotResult<DepotStream> CloseStream(StringView root);

	// ----------------------------------
	// Stacks and pancakes
	// ----------------------------------

	DepotResult<DepotStack> CreateStack(UserId user, StringView name, StringView stream_root);
	DepotResult<DepotStack> FindStack(StringView name);
	DepotResult<Array<DepotStack>> ListStacks();

	DepotResult<DepotPublishedPancake> PublishPancake(
		UserId user,
		StackId stack,
		StringView version,
		ChangeId change,
		StringView notes);

	DepotResult<DepotPancake> GetPancake(StackId stack, StringView version);
	DepotResult<DepotPancake> GetTopPancake(StackId stack);

	DepotResult<Array<DepotPancake>> ListPancakes(
		StackId stack,
		uint32 max_pancakes,
		Optional<uint32> before = {},
		bool include_withdrawn = false);

	DepotResult<DepotPancake> SetPancakeWithdrawn(StackId stack, StringView version, bool withdrawn);

	// ----------------------------------
	// Workspaces
	// ----------------------------------

	DepotResult<DepotWorkspace> CreateWorkspace(UserId owner, const DepotWorkspaceSettings& settings);
	DepotResult<DepotWorkspace> UpdateWorkspace(WorkspaceId workspace, UserId user, const DepotWorkspaceSettings& settings);
	DepotResult<uint32> DeleteWorkspace(WorkspaceId workspace, UserId user, bool force = false);
	DepotResult<DepotWorkspace> FindWorkspace(StringView name);
	DepotResult<DepotWorkspace> GetWorkspace(WorkspaceId workspace);
	DepotResult<DepotWorkspace> GetOwnedWorkspace(WorkspaceId workspace, UserId user);
	DepotResult<Array<DepotWorkspace>> ListWorkspaces(Optional<UserId> owner = {});

	// ----------------------------------
	// Opened files
	// ----------------------------------

	DepotResult<Array<DepotOpenedFile>> OpenForAdd(WorkspaceId workspace, UserId user, Span<const DepotAddFile> files);
	DepotResult<Array<DepotOpenedFile>> RevertFiles(WorkspaceId workspace, UserId user, Span<const PathPattern> patterns);

	DepotResult<> ForEachOpened(WorkspaceId workspace, DepotOpenedFileCallback on_file);
	DepotResult<> ForEachStreamOpened(StreamId stream, DepotStreamOpenedCallback on_file);

	DepotResult<Array<DepotOpenedFile>> OpenFiles(
		WorkspaceId workspace,
		UserId user,
		PendingChangeId change,
		EFileAction action,
		Span<const DepotOpenFile> files);

	DepotResult<Array<DepotMovedFile>> MoveFiles(
		WorkspaceId workspace,
		UserId user,
		PendingChangeId change,
		Span<const DepotMoveFile> moves);

	DepotResult<Array<DepotRevertedFile>> RevertOpened(
		WorkspaceId workspace,
		UserId user,
		Span<const PathPattern> patterns,
		Optional<PendingChangeId> only_change = {});

	DepotResult<Array<DepotOpenedFile>> ReopenFiles(
		WorkspaceId workspace,
		UserId user,
		Span<const PathPattern> patterns,
		Optional<PendingChangeId> change,
		Optional<FileType> type);

	// ----------------------------------
	// Locks
	// ----------------------------------

	DepotResult<Array<DepotOpenedFile>> LockFiles(WorkspaceId workspace, UserId user, Span<const PathPattern> patterns);

	DepotResult<DepotUnlockResult> UnlockFiles(
		WorkspaceId workspace,
		UserId user,
		Span<const PathPattern> patterns,
		bool force);

	DepotResult<Optional<DepotLockHolder>> FindLock(StreamId stream, StringView path);

	// ----------------------------------
	// Pending changes
	// ----------------------------------

	DepotResult<DepotCreatedPendingChange> CreatePendingChange(
		WorkspaceId workspace,
		UserId user,
		StringView description,
		const UUID& create_key = UUID::Invalid());

	DepotResult<DepotPendingChange> UpdatePendingChange(
		WorkspaceId workspace,
		UserId user,
		PendingChangeId change,
		StringView description);

	DepotResult<bool> DeletePendingChange(WorkspaceId workspace, UserId user, PendingChangeId change);

	DepotResult<Array<DepotPendingChange>> ListPendingChanges(
		Optional<WorkspaceId> workspace = {},
		Optional<StreamId> stream = {});

	// ----------------------------------
	// Resolve (merge)
	// ----------------------------------

	DepotResult<Array<DepotOpenedFile>> MarkNeedsResolve(
		WorkspaceId workspace,
		UserId user,
		Span<const String> paths,
		ChangeId have_change);

	DepotResult<Array<DepotOpenedFile>> MarkNeedsResolve(
		WorkspaceId workspace,
		UserId user,
		Span<const DepotScheduleResolveEntry> entries);

	DepotResult<Array<DepotOpenedFile>> RecordResolves(WorkspaceId workspace, UserId user, Span<const DepotResolveEntry> entries);

	DepotResult<DepotOpenedFile> RecordResolve(
		WorkspaceId workspace,
		UserId user,
		StringView path,
		ChangeId new_base,
		EDepotResolveHow how);

	// ----------------------------------
	// Project typemap and permissions
	// ----------------------------------

	DepotResult<TypeMap> GetTypeMap();
	DepotResult<> SetTypeMap(const TypeMap& type_map);
	DepotResult<PermissionsTable> GetPermissions();
	DepotResult<> SetPermissions(const PermissionsTable& permissions);

	// ----------------------------------
	// Contents and chunks
	// ----------------------------------

	DepotResult<> RecordContents(Span<const ChunkedContent> contents);
	DepotResult<> SetContentVerified(const ContentHash& id, bool matches);
	DepotResult<> SetVerifiedContent(const ChunkedContent& content, bool matches);
	DepotResult<> SetVerifiedContents(Span<const DepotVerifiedContent> updates);
	DepotResult<> RecordStagedChunks(Span<const DepotChunk> chunks, uint64 time);
	DepotResult<> FindMissingChunks(Span<const ContentHash> hashes, Array<ContentHash>& out_missing);
	DepotResult<> FindKnownContents(Span<const ContentHash> ids, Array<ContentHash>& out_known);
	DepotResult<> ForEachChunkList(Span<const ContentHash> ids, DepotChunkListCallback on_content);

	// ----------------------------------
	// Submit
	// ----------------------------------

	DepotResult<DepotBeginResult> BeginSubmit(const DepotSubmitPlan& plan);

	DepotResult<> ForEachUnverifiedContent(const UUID& submit_key, DepotChunkListCallback on_content);

	DepotResult<> ForEachUnverifiedContent(
		WorkspaceId workspace,
		UserId user,
		const UUID& submit_key,
		DepotChunkListCallback on_content);

	DepotResult<DepotCommitResult> CommitSubmit(
		WorkspaceId workspace,
		UserId user,
		const UUID& submit_key,
		PendingChangeId change);

	DepotResult<uint64> RemoveStalePlans(uint64 time);

	// ----------------------------------
	// Shelves
	// ----------------------------------

	DepotResult<DepotShelvePrepareResult> PrepareShelveContents(const DepotShelvePlan& plan);

	DepotResult<DepotShelveResult> CommitShelve(const DepotShelvePlan& plan);
	DepotResult<Array<DepotShelf>> ListShelves(Optional<UserId> owner = {}, Optional<StreamId> stream = {});
	DepotResult<DepotShelf> DescribeShelf(PendingChangeId change, Array<DepotShelvedFile>& out_files);

	DepotResult<DepotDeleteShelfResult> DeleteShelf(
		PendingChangeId change,
		UserId user,
		bool is_admin,
		Span<const PathPattern> patterns);

	DepotResult<Array<DepotUnshelveFile>> UnshelveFiles(
		WorkspaceId workspace,
		UserId user,
		PendingChangeId shelf_change,
		PendingChangeId target_change,
		bool force,
		Span<const DepotUnshelveEntry> entries);

	DepotResult<DepotCommitResult> SubmitShelf(
		UserId user,
		const UUID& submit_key,
		PendingChangeId change,
		StringView description_override = StringView(),
		DepotShelfPathCheck check_path = nullptr);

	// ----------------------------------
	// Queries
	// ----------------------------------

	DepotResult<ChangeId> GetLatestChange();

	DepotResult<ChangeId> ForEachFileAt(
		StreamId stream,
		Optional<ChangeId> change,
		const DepotFileFilter& filter,
		DepotRevisionCallback on_file,
		bool include_deleted = false);

	DepotResult<> ForEachFileChanged(
		StreamId stream,
		ChangeId from,
		ChangeId to,
		const DepotFileFilter& filter,
		DepotRevisionCallback on_file);

	DepotResult<> ForEachFileBetween(
		StreamId stream,
		ChangeId from,
		ChangeId to,
		const DepotFileFilter& filter,
		EDepotFileOrder order,
		DepotRevisionCallback on_file);

	DepotResult<Array<DepotChange>> GetChanges(
		StreamId stream,
		const DepotFileFilter& filter,
		uint32 max_changes,
		Optional<ChangeId> before = {},
		const DepotChangeFilter* change_filter = nullptr);

	DepotResult<DepotChange> UpdateChangeDescription(
		ChangeId change,
		UserId user,
		bool is_admin,
		StringView description);

	DepotResult<DepotChange> DescribeChange(ChangeId change, DepotRevisionCallback on_file = nullptr);

	DepotResult<bool> ChangeHasMatchingFile(
		ChangeId change,
		FunctionRef<bool(StringView path, StringView folded_path)> matches);

	DepotResult<DepotChange> DescribeChangeHeader(ChangeId change, bool count_files = false);

	DepotResult<Array<DepotLogEntry>> GetFileLog(
		StreamId stream,
		StringView path,
		uint32 max_revisions,
		Optional<ChangeId> up_to = {});

	DepotResult<DepotRevision> ResolveRevision(StreamId stream, StringView path, const RevisionSelector& selector);

private:
	DepotResult<DepotInitInfo> InitDatabase(
		StringView database_path,
		StringView admin_name,
		StringView admin_password_hash,
		uint32 reader_count);

	DepotResult<> OpenPool(StringView database_path, uint32 reader_count, bool create);

private:
	DatabasePool mPool;
	UUID mServerId = UUID::Invalid();
};

} // namespace CR
