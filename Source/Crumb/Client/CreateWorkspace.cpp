// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/CreateWorkspace.hpp>

#include <Core/Format.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>
#include <Crumb/Common/Protocol/WorkspaceMessages.hpp>

namespace CR {

ClientResult<CreateWorkspaceResult> CreateWorkspace(Connection& connection, const CreateWorkspaceOptions& options)
{
	WorkspaceConfig config;
	config.Server = connection.GetServer();
	config.Name = options.Name;
	config.Stream = options.Stream;
	config.LineEndings = options.LineEndings;

	Array<String> view = options.View;

	if (view.IsEmpty())
	{
		view.PushBack(String("..."));
	}

	for (const String& line : view)
	{
		CR_TRY(config.View.AddLine(line.View()));
	}

	CR_TRY(config.Validate());

	if (options.Root.IsEmpty())
	{
		return RemoteError(Error(String("A workspace needs a root folder")));
	}

	CreateWorkspaceRequest request;
	request.Workspace.Name = options.Name;
	request.Workspace.Host = options.Host;
	request.Workspace.Root = options.Root;
	request.Workspace.Stream = options.Stream;
	request.Workspace.View = view;
	CR_TRY_ASSIGN(CreateWorkspaceResponse response, connection.Request<CreateWorkspaceResponse>(request));

	Result<Workspace> created = Workspace::Create(options.Root.View(), config);

	if (!created)
	{
		if (response.bCreated)
		{
			DeleteWorkspaceRequest undo;
			undo.Name = options.Name;
			(void)connection.Request<DeleteWorkspaceResponse>(undo);
		}

		return RemoteError(CR_MAKE_ERROR("The workspace {} can't be made at {}: {}", options.Name, options.Root, created.error().Message()));
	}

	CreateWorkspaceResult result;
	result.Record = std::move(response.Workspace);
	result.bCreatedOnServer = response.bCreated;
	result.Root = created->GetRoot();

	return result;
}

} // namespace CR
