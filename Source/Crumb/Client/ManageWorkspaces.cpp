// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/ManageWorkspaces.hpp>

#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Protocol/WorkspaceMessages.hpp>

namespace CR {

ClientResult<Array<WorkspaceRecord>> ListWorkspaces(Connection& connection, StringView owner_name, StringView stream)
{
	ListWorkspacesRequest request;
	request.OwnerName = owner_name;
	request.Stream = stream;
	Array<WorkspaceRecord> workspaces;
	CR_TRY(connection.RequestStream<ListWorkspacesResponse>(request, [&](ListWorkspacesResponse&& frame) -> Result<> {
		for (WorkspaceRecord& record : frame.Workspaces)
		{
			workspaces.PushBack(std::move(record));
		}

		return {};
	}));

	return workspaces;
}

ClientResult<WorkspaceRecord> UpdateWorkspace(
	Workspace& workspace,
	Connection& connection,
	const UpdateWorkspaceOptions& options)
{
	WorkspaceConfig next = workspace.GetConfig();

	if (options.Stream.HasValue())
	{
		CR_TRY(ValidateStreamRoot(options.Stream->View()));
		next.Stream = *options.Stream;
	}

	if (options.LineEndings.HasValue())
	{
		next.LineEndings = *options.LineEndings;
	}

	if (options.View.HasValue())
	{
		WorkspaceView parsed_view;

		if (options.View->IsEmpty())
		{
			CR_TRY(parsed_view.AddLine("..."));
		}
		else
		{
			for (const String& line : *options.View)
			{
				CR_TRY(parsed_view.AddLine(line.View()));
			}
		}

		next.View = std::move(parsed_view);
	}

	CR_TRY(next.Validate());

	UpdateWorkspaceRequest request;
	request.Workspace.Name = next.Name;
	request.Workspace.Host = options.Host.HasValue() ? *options.Host : String();
	request.Workspace.Root = String(workspace.GetRoot());
	request.Workspace.Stream = next.Stream;

	for (size_t index = 0; index < next.View.Lines().Size(); ++index)
	{
		request.Workspace.View.PushBack(next.View.FormatLine(index));
	}

	CR_TRY_ASSIGN(const UpdateWorkspaceResponse response, connection.Request<UpdateWorkspaceResponse>(request));
	CR_TRY(workspace.SetConfig(std::move(next)));

	return response.Workspace;
}

ClientResult<DeleteWorkspaceResult> DeleteWorkspace(Connection& connection, StringView name, bool force)
{
	if (name.IsEmpty())
	{
		return RemoteError(Error(String("Name the workspace to delete")));
	}

	DeleteWorkspaceRequest request;
	request.Name = name;
	request.bForce = force;
	CR_TRY_ASSIGN(const DeleteWorkspaceResponse response, connection.Request<DeleteWorkspaceResponse>(request));

	DeleteWorkspaceResult result;
	result.bDeleted = response.bDeleted;
	result.RevertedCount = response.RevertedCount;

	return result;
}

} // namespace CR
