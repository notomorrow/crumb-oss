// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerPermissions.hpp>
#include <Crumb/Server/Session/StoredContentCheck.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

namespace {

DepotResult<> VerifyPlanContents(ServerSession& session, WorkspaceId workspace, const UUID& submit_key)
{
	Depot& depot = session.GetDepot();
	Optional<DepotError> missing;

	struct VerifiedEntry
	{
		ChunkedContent Content;
		bool bMatches = false;
	};

	Array<VerifiedEntry> verified;

	DepotResult<> walked = depot.ForEachUnverifiedContent(
		workspace,
		session.GetUser(),
		submit_key,
		[&](const ChunkedContent& content) -> Result<> {
			CR_TRY_ASSIGN(
				const EStoredContentCheck check,
				CheckStoredContent(session.GetStore(), content, session.GetTasks(), session.GetContext().pStopping));

			if (check == EStoredContentCheck::MissingChunk)
			{
				if (!missing.HasValue())
				{
					missing = CR_MAKE_DEPOT_ERROR(
						MissingChunks,
						"The chunks of content {} haven't all been uploaded, so the submit can't commit yet",
						content.Id);
				}

				return {};
			}

			VerifiedEntry& entry = verified.EmplaceBack();
			entry.Content = content;
			entry.bMatches = check == EStoredContentCheck::Matches;

			return {};
		});

	if (!walked.has_value() && walked.error().Code() != EErrorCode::NotFound)
	{
		return walked;
	}

	if (!verified.IsEmpty())
	{
		Array<DepotVerifiedContent> updates;
		updates.Reserve(verified.Size());

		for (const VerifiedEntry& entry : verified)
		{
			updates.PushBack(DepotVerifiedContent{&entry.Content, entry.bMatches});
		}

		CR_TRY(depot.SetVerifiedContents(Span<const DepotVerifiedContent>(updates.Data(), updates.Size())));
	}

	if (missing.HasValue())
	{
		return std::move(*missing);
	}

	return {};
}

} // namespace

DepotResult<> HandleBeginSubmit(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	Result<SubmitPlan> received = ReceiveBeginSubmit(session.GetStream(), request);

	if (!received.has_value())
	{
		session.CloseAfterReply();

		return DepotError(EErrorCode::InvalidArgument, String(received.error().Message()));
	}

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	SubmitPlan& plan = *received;
	Array<DepotSubmitFile> files;
	files.Reserve(plan.Files.Size());

	for (SubmitFile& submitted : plan.Files)
	{
		CR_TRY(permissions.Check(workspace->StreamRoot.View(), submitted.Record.StreamPath.View(), EPathAccess::Write));

		if (!submitted.Record.MoveSource.IsEmpty())
		{
			CR_TRY(permissions.Check(workspace->StreamRoot.View(), submitted.Record.MoveSource.View(), EPathAccess::Write));
		}

		DepotSubmitFile& file = files.EmplaceBack();
		file.Path = std::move(submitted.Record.StreamPath);
		file.Action = submitted.Record.Action;
		file.BaseChange = submitted.Record.BaseChange;
		file.Type = submitted.Record.Type;
		file.Content = submitted.Record.ContentId;
		file.Size = submitted.Record.Size;
		file.MoveSource = std::move(submitted.Record.MoveSource);
		file.Chunks = std::move(submitted.Chunks);
	}

	DepotSubmitPlan depot_plan;
	depot_plan.Workspace = workspace->Id;
	depot_plan.User = session.GetUser();
	depot_plan.SubmitKey = plan.SubmitKey;
	depot_plan.Change = plan.Change;
	depot_plan.Description = std::move(plan.Description);
	depot_plan.Files = Span<const DepotSubmitFile>(files.Data(), files.Size());

	CR_TRY_ASSIGN(const DepotBeginResult begun, session.GetDepot().BeginSubmit(depot_plan));
	CR_TRY(SendBeginSubmitResponse(session.GetStream(), request.Header.RequestId, begun.Submitted, begun.MissingChunks));

	return {};
}

DepotResult<> HandleCommitSubmit(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const CommitSubmitRequest commit, DecodeRequest<CommitSubmitRequest>(session, request));
	CR_TRY(VerifyPlanContents(session, workspace->Id, commit.SubmitKey));
	CR_TRY(session.GetStore().Sync());
	CR_TRY_ASSIGN(
		const DepotCommitResult committed,
		session.GetDepot().CommitSubmit(workspace->Id, session.GetUser(), commit.SubmitKey, commit.Change));

	CommitSubmitResponse response;
	response.Change = committed.Change;
	response.Time = committed.Time;
	response.bAlreadyCommitted = committed.bAlreadyCommitted;

	return SendResponse(session, request, response);
}

DepotResult<> HandleSubmitShelf(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SubmitShelfRequest submit, DecodeRequest<SubmitShelfRequest>(session, request));
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	CR_TRY_ASSIGN(
		const DepotCommitResult committed,
		session.GetDepot().SubmitShelf(
			session.GetUser(),
			submit.SubmitKey,
			submit.Change,
			submit.Description.View(),
			[&permissions](StringView stream_root, StringView stream_path) -> DepotResult<> {
				return permissions.Check(stream_root, stream_path, EPathAccess::Write);
			}));

	SubmitShelfResponse response;
	response.Change = committed.Change;
	response.Time = committed.Time;
	response.bAlreadyCommitted = committed.bAlreadyCommitted;

	return SendResponse(session, request, response);
}

} // namespace CR
