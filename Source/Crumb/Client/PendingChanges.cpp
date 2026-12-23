// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/PendingChanges.hpp>

#include <Core/Format.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/PendingChangeMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

namespace {

bool EqualsIgnoringCase(StringView left, StringView right)
{
	if (left.Size() != right.Size())
	{
		return false;
	}

	for (size_t index = 0; index < left.Size(); ++index)
	{
		char a = left[index];
		char b = right[index];
		a = (a >= 'A' && a <= 'Z') ? static_cast<char>(a - 'A' + 'a') : a;
		b = (b >= 'A' && b <= 'Z') ? static_cast<char>(b - 'A' + 'a') : b;

		if (a != b)
		{
			return false;
		}
	}

	return true;
}

} // namespace

Result<PendingChangeId> ParsePendingChangeId(StringView text)
{
	const StringView trimmed = text.Trimmed();

	if (EqualsIgnoringCase(trimmed, "default"))
	{
		return kDefaultPendingChange;
	}

	if (trimmed.Size() < 2 || (trimmed[0] != 'p' && trimmed[0] != 'P') || trimmed.Size() > 21)
	{
		return CR_MAKE_ERROR("'{}' is not a pending change; write it as p31, or default", text);
	}

	uint64 value = 0;

	for (size_t index = 1; index < trimmed.Size(); ++index)
	{
		const char digit = trimmed[index];

		if (digit < '0' || digit > '9' || value > (~uint64(0) - 9) / 10)
		{
			return CR_MAKE_ERROR("'{}' is not a pending change; write it as p31, or default", text);
		}

		value = value * 10 + static_cast<uint64>(digit - '0');
	}

	return PendingChangeId(value);
}

String FormatPendingChangeId(PendingChangeId change)
{
	if (change == kDefaultPendingChange)
	{
		return String("default");
	}

	return Format("{}", change);
}

ClientResult<PendingChangeRecord> CreatePendingChange(Connection& connection, StringView description)
{
	CreatePendingChangeRequest request;
	request.CreateKey = UUID();

	if (request.CreateKey == UUID::Invalid())
	{
		return RemoteError(Error(String("Couldn't make a key for the new pending change")));
	}

	request.Description = description;
	CR_TRY_ASSIGN(CreatePendingChangeResponse response, connection.Request<CreatePendingChangeResponse>(request));

	return std::move(response.Change);
}

ClientResult<PendingChangeRecord> UpdatePendingChange(Connection& connection, PendingChangeId change, StringView description)
{
	if (change == kDefaultPendingChange)
	{
		return RemoteError(Error(String("The default change can't be edited or deleted; name a numbered change such as p31")));
	}

	UpdatePendingChangeRequest request;
	request.Change = change;
	request.Description = description;
	CR_TRY_ASSIGN(UpdatePendingChangeResponse response, connection.Request<UpdatePendingChangeResponse>(request));

	return std::move(response.Change);
}

ClientResult<bool> DeletePendingChange(Connection& connection, PendingChangeId change)
{
	if (change == kDefaultPendingChange)
	{
		return RemoteError(Error(String("The default change can't be edited or deleted; name a numbered change such as p31")));
	}

	DeletePendingChangeRequest request;
	request.Change = change;
	CR_TRY_ASSIGN(const DeletePendingChangeResponse response, connection.Request<DeletePendingChangeResponse>(request));

	return response.bDeleted;
}

ClientResult<Array<PendingChangeRecord>> ListPendingChanges(Connection& connection, bool all_workspaces)
{
	ListPendingChangesRequest request;
	request.bAllWorkspaces = all_workspaces;
	Array<PendingChangeRecord> changes;
	CR_TRY(connection.RequestStream<ListPendingChangesResponse>(request, [&](ListPendingChangesResponse&& frame) -> Result<> {
		for (PendingChangeRecord& change : frame.Changes)
		{
			changes.PushBack(std::move(change));
		}

		return {};
	}));

	return changes;
}

ClientResult<OpeningResult> ReopenFiles(Workspace& workspace, Connection& connection, const ReopenOptions& options)
{
	if (options.Paths.IsEmpty())
	{
		return RemoteError(Error(String("Name the opened files to move")));
	}

	if (!options.Change.HasValue() && !options.Type.HasValue())
	{
		return RemoteError(Error(String("Name a pending change or a type for the files")));
	}

	CR_TRY_ASSIGN(const Array<String> patterns, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));
	OpeningResult result;

	for (size_t start = 0; start < patterns.Size(); start += kMaxPatternsPerRequest)
	{
		ReopenFilesRequest request;
		request.bSetChange = options.Change.HasValue();
		request.Change = options.Change.HasValue() ? *options.Change : kDefaultPendingChange;
		request.bSetType = options.Type.HasValue();
		request.Type = options.Type.HasValue() ? *options.Type : FileType();

		for (size_t index = start; index < std::min(patterns.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(patterns[index]);
		}

		HaveListBatch batch;
		CR_TRY(connection.RequestStream<ReopenFilesResponse>(request, [&](ReopenFilesResponse&& frame) -> Result<> {
			for (OpenedRecord& record : frame.Files)
			{
				if (record.IsRefused())
				{
					result.Refused.PushBack(std::move(record));
					continue;
				}

				batch.OpenedUpserts.PushBack(ToOpenedRow(record));
				result.Opened.PushBack(std::move(record));
			}

			return {};
		}));

		CR_TRY(workspace.GetHaveList().Apply(batch));
	}

	return result;
}

} // namespace CR
