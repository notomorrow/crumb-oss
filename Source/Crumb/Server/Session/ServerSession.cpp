// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/ServerSession.hpp>

#include <Core/Format.hpp>
#include <Core/Utf8.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/ServerLog.hpp>
#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <utility>

namespace CR {

namespace {

enum class ERequestNeeds : uint8
{
	Nothing,
	Hello,
	Login,
	Workspace,
};

struct RequestRoute
{
	RequestHandler Handler = nullptr;
	ERequestNeeds Needs = ERequestNeeds::Login;
};

RequestRoute FindRoute(EMessageType type)
{
	switch (type)
	{
	case EMessageType::Hello:
		return {&HandleHello, ERequestNeeds::Nothing};
	case EMessageType::Login:
		return {&HandleLogin, ERequestNeeds::Hello};
	case EMessageType::Logout:
		return {&HandleLogout, ERequestNeeds::Hello};
	case EMessageType::UseWorkspace:
		return {&HandleUseWorkspace, ERequestNeeds::Login};
	case EMessageType::CreateWorkspace:
		return {&HandleCreateWorkspace, ERequestNeeds::Login};
	case EMessageType::UpdateWorkspace:
		return {&HandleUpdateWorkspace, ERequestNeeds::Login};
	case EMessageType::DeleteWorkspace:
		return {&HandleDeleteWorkspace, ERequestNeeds::Login};
	case EMessageType::ListWorkspaces:
		return {&HandleListWorkspaces, ERequestNeeds::Login};
	case EMessageType::ListFiles:
		return {&HandleListFiles, ERequestNeeds::Login};
	case EMessageType::ListChangedFiles:
		return {&HandleListChangedFiles, ERequestNeeds::Login};
	case EMessageType::ListChanges:
		return {&HandleListChanges, ERequestNeeds::Login};
	case EMessageType::DescribeChange:
		return {&HandleDescribeChange, ERequestNeeds::Login};
	case EMessageType::FileLog:
		return {&HandleFileLog, ERequestNeeds::Login};
	case EMessageType::ResolveRevisions:
		return {&HandleResolveRevisions, ERequestNeeds::Login};
	case EMessageType::UpdateChange:
		return {&HandleUpdateChange, ERequestNeeds::Login};
	case EMessageType::CreateStream:
		return {&HandleCreateStream, ERequestNeeds::Login};
	case EMessageType::ListStreams:
		return {&HandleListStreams, ERequestNeeds::Login};
	case EMessageType::CloseStream:
		return {&HandleCloseStream, ERequestNeeds::Login};
	case EMessageType::CreateStack:
		return {&HandleCreateStack, ERequestNeeds::Login};
	case EMessageType::ListStacks:
		return {&HandleListStacks, ERequestNeeds::Login};
	case EMessageType::PublishPancake:
		return {&HandlePublishPancake, ERequestNeeds::Login};
	case EMessageType::ListPancakes:
		return {&HandleListPancakes, ERequestNeeds::Login};
	case EMessageType::GetPancake:
		return {&HandleGetPancake, ERequestNeeds::Login};
	case EMessageType::WithdrawPancake:
		return {&HandleWithdrawPancake, ERequestNeeds::Login};
	case EMessageType::OpenFiles:
		return {&HandleOpenFiles, ERequestNeeds::Workspace};
	case EMessageType::MoveFiles:
		return {&HandleMoveFiles, ERequestNeeds::Workspace};
	case EMessageType::RevertFiles:
		return {&HandleRevertFiles, ERequestNeeds::Workspace};
	case EMessageType::ReopenFiles:
		return {&HandleReopenFiles, ERequestNeeds::Workspace};
	case EMessageType::LockFiles:
		return {&HandleLockFiles, ERequestNeeds::Workspace};
	case EMessageType::UnlockFiles:
		return {&HandleUnlockFiles, ERequestNeeds::Workspace};
	case EMessageType::ListOpened:
		return {&HandleListOpened, ERequestNeeds::Workspace};
	case EMessageType::CreatePendingChange:
		return {&HandleCreatePendingChange, ERequestNeeds::Workspace};
	case EMessageType::UpdatePendingChange:
		return {&HandleUpdatePendingChange, ERequestNeeds::Workspace};
	case EMessageType::DeletePendingChange:
		return {&HandleDeletePendingChange, ERequestNeeds::Workspace};
	case EMessageType::ListPendingChanges:
		return {&HandleListPendingChanges, ERequestNeeds::Workspace};
	case EMessageType::ScheduleResolve:
		return {&HandleScheduleResolve, ERequestNeeds::Workspace};
	case EMessageType::RecordResolve:
		return {&HandleRecordResolve, ERequestNeeds::Workspace};
	case EMessageType::GetChunkLists:
		return {&HandleGetChunkLists, ERequestNeeds::Login};
	case EMessageType::HasChunks:
		return {&HandleHasChunks, ERequestNeeds::Login};
	case EMessageType::PutChunks:
		return {&HandlePutChunks, ERequestNeeds::Login};
	case EMessageType::GetChunks:
		return {&HandleGetChunks, ERequestNeeds::Login};
	case EMessageType::BeginSubmit:
		return {&HandleBeginSubmit, ERequestNeeds::Workspace};
	case EMessageType::CommitSubmit:
		return {&HandleCommitSubmit, ERequestNeeds::Workspace};
	case EMessageType::SubmitShelf:
		return {&HandleSubmitShelf, ERequestNeeds::Login};
	case EMessageType::ShelveFiles:
		return {&HandleShelveFiles, ERequestNeeds::Workspace};
	case EMessageType::ListShelves:
		return {&HandleListShelves, ERequestNeeds::Login};
	case EMessageType::DescribeShelf:
		return {&HandleDescribeShelf, ERequestNeeds::Login};
	case EMessageType::DeleteShelf:
		return {&HandleDeleteShelf, ERequestNeeds::Login};
	case EMessageType::UnshelveFiles:
		return {&HandleUnshelveFiles, ERequestNeeds::Workspace};
	case EMessageType::CreateDepot:
		return {&HandleCreateDepot, ERequestNeeds::Login};
	case EMessageType::CreateUser:
		return {&HandleCreateUser, ERequestNeeds::Login};
	case EMessageType::GetServerInfo:
		return {&HandleGetServerInfo, ERequestNeeds::Login};
	default:
		return {};
	}
}

constexpr size_t kMaxBeginSubmitFrames =
	kMaxSubmitFiles / kMaxSubmitFilesPerFrame + kMaxSubmitChunks / kMaxChunkEntriesPerFrame + 1;

constexpr uint32 kPreAuthMaxFramePayload = 64 * kKiB;

constexpr uint32 kPreAuthIdleMilliseconds = 30'000;

constexpr size_t kMaxPathsInText = 64;

constexpr size_t kMaxHoldersInText = 8;

String DescribeFailure(const DepotError& error)
{
	String text(error.Message());
	const Array<String>& paths = error.Paths();

	if (!paths.IsEmpty() && !text.View().Contains(paths[0].View()))
	{
		text.Append(": ");

		for (size_t index = 0; index < paths.Size() && index < kMaxPathsInText; ++index)
		{
			if (index > 0)
			{
				text.Append(", ");
			}

			text.Append(paths[index].View());
		}

		if (paths.Size() > kMaxPathsInText)
		{
			text.Append(Format(" and {} more", paths.Size() - kMaxPathsInText).View());
		}
	}

	const Array<DepotLockHolder>& holders = error.LockHolders();

	for (size_t index = 0; index < holders.Size() && index < kMaxHoldersInText; ++index)
	{
		const DepotLockHolder& holder = holders[index];
		text.Append(Format(
						"{}{} is locked by {} in workspace {} since {}",
						index == 0 ? "; " : ", ",
						holder.Path,
						holder.UserName,
						holder.WorkspaceName,
						holder.Since)
		                .View());
	}

	return text;
}

} // namespace

ServerSession::ServerSession(const ServerContext& context, NetSocketTCP socket, uint64 id, uint32 idle_milliseconds)
	: mContext(context), mStream(std::move(socket), *context.pStopping), mId(id), mIdleMilliseconds(idle_milliseconds)
{
}

void ServerSession::SetUser(UserId user, StringView name, bool admin, StringView token)
{
	mUser = user;
	mUserName = name;
	mLoginToken = token;
	mLoginTokenHash.Unset();

	if (const Optional<ContentHash> bytes = ContentHash::TryParse(token); bytes.HasValue())
	{
		mLoginTokenHash = HashContent(ConstByteView(reinterpret_cast<const std::byte*>(bytes->Bytes), ContentHash::kSize));
	}

	mbAdmin = admin;
	mWorkspace.Unset();
}

void ServerSession::Run()
{
	String reason("the client closed it");

	while (true)
	{
		const uint32 idle_limit =
			IsAuthenticated() ? mIdleMilliseconds : std::min(mIdleMilliseconds, kPreAuthIdleMilliseconds);
		Result<bool> waited = mStream.WaitForRequest(idle_limit);

		if (!waited.has_value())
		{
			reason = waited.error().Message();
			break;
		}

		if (!*waited)
		{
			reason = Format("it was idle for {} seconds", idle_limit / 1000);
			break;
		}

		const uint32 max_payload = IsAuthenticated() ? kMaxFramePayload : kPreAuthMaxFramePayload;
		Result<Frame> frame = ReadFrame(mStream, max_payload);

		if (!frame.has_value())
		{
			if (!mStream.IsBroken())
			{
				reason = Format("it sent a frame that can't be read: {}", frame.error().Message());
				(void)SendError(mStream, 0, EMessageType::Error, EErrorCode::InvalidArgument, frame.error().Message());
			}
			else if (!IsStopping())
			{
				reason = frame.error().Message();
			}
			else
			{
				reason = "the server is stopping";
			}

			break;
		}

		if (!Serve(*frame))
		{
			reason = mStream.IsBroken() ? String("the connection failed") : String("it broke the protocol");
			break;
		}
	}

	mStream.Close();
	gLogServer.Info("Connection {} closed, as {}", mId, reason.View());
}

bool ServerSession::Serve(const Frame& request)
{
	const FrameHeader& header = request.Header;
	const bool more = HasAnyFlag(header.Flags, EFrameFlags::More);

	if (HasAnyFlag(header.Flags, EFrameFlags::Error) || !IsKnownMessageType(header.Type) || header.Type == EMessageType::Error || (more && header.Type != EMessageType::BeginSubmit && header.Type != EMessageType::ShelveFiles))
	{
		SendFailure(
			request,
			DepotError(EErrorCode::InvalidArgument, Format("A request can't be a {} frame with flags {}", header.Type, header.Flags)));

		return false;
	}

	const RequestRoute route = FindRoute(header.Type);
	Optional<DepotError> refusal;

	if (route.Handler == nullptr)
	{
		refusal = DepotError(EErrorCode::InvalidArgument, Format("This server doesn't serve {} requests yet", header.Type));
	}
	else if (route.Needs == ERequestNeeds::Hello && mProtocolVersion == 0)
	{
		refusal = DepotError(EErrorCode::InvalidArgument, Format("A {} request must follow Hello", header.Type));
	}
	else if (route.Needs >= ERequestNeeds::Login && !IsAuthenticated())
	{
		refusal = DepotError(EErrorCode::Unauthenticated, Format("A {} request needs a login first", header.Type));
	}
	else if (route.Needs == ERequestNeeds::Workspace && !mWorkspace.HasValue())
	{
		refusal = DepotError(EErrorCode::NoWorkspace, Format("A {} request needs UseWorkspace first", header.Type));
	}

	if (!refusal.HasValue() && route.Needs >= ERequestNeeds::Login)
	{
		DepotResult<UserId> valid = mLoginTokenHash.HasValue()
		                                ? mContext.pDepot->ValidateTokenHash(*mLoginTokenHash)
		                                : mContext.pDepot->ValidateToken(mLoginToken.View());

		if (!valid.has_value())
		{
			if (valid.error().Code() == EErrorCode::Unauthenticated)
			{
				SetUser(UserId{}, "", false);
			}

			refusal = std::move(valid.error());
		}
		else if (*valid != mUser)
		{
			SetUser(UserId{}, "", false);
			refusal = DepotError(EErrorCode::Unauthenticated, "The session's login token is no longer valid");
		}
	}

	if (!refusal.HasValue() && route.Needs == ERequestNeeds::Workspace)
	{
		DepotResult<DepotWorkspace> current = mContext.pDepot->GetOwnedWorkspace(mWorkspace->Id, mUser);

		if (!current.has_value())
		{
			if (current.error().Code() == EErrorCode::NotFound || current.error().Code() == EErrorCode::PermissionDenied)
			{
				UnbindWorkspace();
			}

			refusal = std::move(current.error());
		}
		else
		{
			mWorkspace->Name = current->Settings.Name;
			mWorkspace->Stream = current->Settings.Stream;
			mWorkspace->StreamRoot = current->StreamRoot;
		}
	}

	if (refusal.HasValue())
	{
		bool draining = more;
		size_t frames = 1;

		while (draining)
		{
			Result<Frame> next = ReadFrame(mStream);

			if (!next.has_value() || next->Header.RequestId != header.RequestId || next->Header.Type != header.Type || ++frames > kMaxBeginSubmitFrames)
			{
				mbCloseAfterReply = true;
				break;
			}

			draining = HasAnyFlag(next->Header.Flags, EFrameFlags::More);
		}

		if (!mStream.IsBroken())
		{
			SendFailure(request, *refusal);
		}

		return !mStream.IsBroken() && !mbCloseAfterReply;
	}

	DepotResult<> handled = route.Handler(*this, request);

	if (!handled.has_value() && !mStream.IsBroken())
	{
		SendFailure(request, handled.error());
	}

	return !mStream.IsBroken() && !mbCloseAfterReply;
}

void ServerSession::SendFailure(const Frame& request, const DepotError& error)
{
	const String message = DescribeFailure(error);

	if (error.Code() == EErrorCode::Internal)
	{
		gLogServer.Warning(
			"Connection {}: a {} request failed inside the server: {}",
			mId,
			request.Header.Type,
			message.View());
	}
	else
	{
		gLogServer.Info(
			"Connection {}: a {} request failed with {}: {}",
			mId,
			request.Header.Type,
			error.Code(),
			message.View());
	}

	const Array<String>& paths = error.Paths();
	(void)SendError(
		mStream,
		request.Header.RequestId,
		request.Header.Type,
		error.Code(),
		message.View(),
		Span<const String>(paths.Data(), paths.Size()));
}

} // namespace CR
