// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Core/Utf8.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>
#include <Crumb/Server/Depot/DepotChange.hpp>
#include <Crumb/Server/Depot/DepotOpenedFile.hpp>
#include <Crumb/Server/Depot/DepotPendingChange.hpp>
#include <Crumb/Server/Depot/DepotRevision.hpp>
#include <Crumb/Server/Depot/DepotShelf.hpp>
#include <Crumb/Server/Depot/DepotWorkspace.hpp>

namespace CR {

FileRecord MakeFileRecord(const DepotRevision& revision)
{
	FileRecord record;
	record.StreamPath = revision.Path;
	record.File = revision.File;
	record.Change = revision.Change;
	record.Action = revision.Action;
	record.Type = revision.Type;

	if (!IsRemovingAction(revision.Action))
	{
		record.ContentId = revision.Content;
		record.Size = revision.Size;
	}

	return record;
}

ChangeRecord MakeChangeRecord(const DepotChange& change, uint32 description_limit)
{
	ChangeRecord record;
	record.Change = change.Id;
	record.User = change.User;
	record.UserName = change.UserName;
	record.WorkspaceName = change.WorkspaceName;
	record.Stream = change.StreamRoot;
	record.Time = change.Time;
	const size_t limit = description_limit == 0 ? kMaxWireTextSize : std::min<size_t>(description_limit, kMaxWireTextSize);
	record.Description = TruncateUtf8(change.Description.View(), limit);

	return record;
}

WorkspaceRecord MakeWorkspaceRecord(const DepotWorkspace& workspace)
{
	WorkspaceRecord record;
	record.Workspace = workspace.Id;
	record.Owner = workspace.Owner;
	record.OwnerName = workspace.OwnerName;
	record.CreateTime = workspace.CreatedTime;
	record.Spec.Name = workspace.Settings.Name;
	record.Spec.Host = workspace.Settings.Host;
	record.Spec.Root = workspace.Settings.Root;
	record.Spec.Stream = workspace.StreamRoot;
	record.Spec.View = workspace.Settings.View;

	return record;
}

OpenedRecord MakeWireOpenedRecord(
	const DepotOpenedFile& file,
	WorkspaceId workspace,
	StringView workspace_name,
	StringView user_name)
{
	OpenedRecord record;
	record.StreamPath = file.Path;
	record.Workspace = workspace;
	record.WorkspaceName = workspace_name;
	record.UserName = user_name;
	record.Change = file.Change;
	record.Action = file.Action;
	record.BaseChange = file.BaseChange;
	record.Type = file.Type;
	record.MoveSource = file.MoveSource;
	record.bLocked = file.bLocked;
	record.HeadChange = file.HeadChange;
	record.bNeedsResolve = file.bNeedsResolve;
	record.LockWorkspaceName = file.LockWorkspaceName;
	record.LockUserName = file.LockUserName;
	record.LockTime = file.LockTime;
	record.MoveTarget = file.MoveTarget;
	record.Refusal = file.Refusal;

	return record;
}

OpenedRecord MakeWireOpenedRecord(const DepotOpenedFile& file, const ServerSession& session)
{
	const SessionWorkspace& workspace = *session.GetWorkspace();

	return MakeWireOpenedRecord(file, workspace.Id, workspace.Name.View(), session.GetUserName());
}

PendingChangeRecord MakeWirePendingChangeRecord(const DepotPendingChange& change)
{
	PendingChangeRecord record;
	record.Change = change.Id;
	record.Workspace = change.Workspace;
	record.WorkspaceName = change.WorkspaceName;
	record.UserName = change.UserName;
	record.CreateTime = change.CreatedTime;
	record.OpenedCount = static_cast<uint32>(change.NumFiles);
	record.Description = TruncateUtf8(change.Description.View(), kMaxWireTextSize);

	return record;
}

ShelfRecord MakeWireShelfRecord(const DepotShelf& shelf, uint32 description_limit)
{
	ShelfRecord record;
	record.Change = shelf.Change;
	record.Owner = shelf.Owner;
	record.OwnerName = shelf.OwnerName;
	record.WorkspaceName = shelf.WorkspaceName;
	record.Stream = shelf.StreamRoot;
	record.Time = shelf.Time;
	record.FileCount = shelf.FileCount;
	record.TotalBytes = shelf.TotalBytes;
	const size_t limit = description_limit == 0 ? kMaxWireTextSize : std::min<size_t>(description_limit, kMaxWireTextSize);
	record.Description = TruncateUtf8(shelf.Description.View(), limit);

	return record;
}

ShelvedFileRecord MakeWireShelvedFileRecord(const DepotShelvedFile& file)
{
	ShelvedFileRecord record;
	record.StreamPath = file.Path;
	record.Action = file.Action;
	record.BaseChange = file.BaseChange;
	record.Type = file.Type;

	if (!IsRemovingAction(file.Action))
	{
		record.ContentId = file.Content;
		record.Size = file.Size;
	}

	record.MoveSource = file.MoveSource;
	record.MoveTarget = file.MoveTarget;

	return record;
}

DepotResult<> ParseRequestPatterns(Span<const String> texts, Array<PathPattern>& out_patterns)
{
	out_patterns.Reserve(texts.Size());

	for (const String& text : texts)
	{
		Result<PathPattern> pattern = PathPattern::Parse(text.View());

		if (!pattern.has_value())
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The pattern {} can't be read: {}", text, pattern.error().Message());
		}

		out_patterns.PushBack(std::move(*pattern));
	}

	return {};
}

DepotResult<const SessionWorkspace*> RequireWorkspace(const ServerSession& session)
{
	if (!session.GetWorkspace().HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(NoWorkspace, "The request needs UseWorkspace first");
	}

	return &*session.GetWorkspace();
}

} // namespace CR
