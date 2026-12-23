// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/FileLocks.hpp>

#include <Core/Format.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

ClientResult<LockFilesResult> LockFiles(Workspace& workspace, Connection& connection, Span<const String> paths, StringView current_folder)
{
	if (paths.IsEmpty())
	{
		return RemoteError(Error(String("Name the opened files to lock")));
	}

	CR_TRY_ASSIGN(const Array<String> patterns, ResolvePathPatterns(workspace, paths, current_folder));
	LockFilesResult result;

	for (size_t start = 0; start < patterns.Size(); start += kMaxPatternsPerRequest)
	{
		LockFilesRequest request;

		for (size_t index = start; index < std::min(patterns.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(patterns[index]);
		}

		HaveListBatch batch;
		CR_TRY(connection.RequestStream<LockFilesResponse>(request, [&](LockFilesResponse&& frame) -> Result<> {
			for (OpenedRecord& record : frame.Files)
			{
				if (record.IsRefused())
				{
					result.Refused.PushBack(std::move(record));
					continue;
				}

				batch.OpenedUpserts.PushBack(ToOpenedRow(record));
				result.Locked.PushBack(std::move(record));
			}

			return {};
		}));

		CR_TRY(workspace.GetHaveList().Apply(batch));
	}

	return result;
}

ClientResult<UnlockFilesResult> UnlockFiles(
	Workspace& workspace,
	Connection& connection,
	Span<const String> paths,
	StringView current_folder,
	bool force)
{
	if (paths.IsEmpty())
	{
		return RemoteError(Error(String("Name the files to unlock")));
	}

	CR_TRY_ASSIGN(const Array<String> patterns, ResolvePathPatterns(workspace, paths, current_folder));
	const String own_name = workspace.GetConfig().Name;
	UnlockFilesResult result;

	for (size_t start = 0; start < patterns.Size(); start += kMaxPatternsPerRequest)
	{
		UnlockFilesRequest request;
		request.bForce = force;

		for (size_t index = start; index < std::min(patterns.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(patterns[index]);
		}

		HaveListBatch batch;
		CR_TRY(connection.RequestStream<UnlockFilesResponse>(request, [&](UnlockFilesResponse&& frame) -> Result<> {
			for (OpenedRecord& record : frame.Unlocked)
			{
				batch.OpenedUpserts.PushBack(ToOpenedRow(record));
				result.Unlocked.PushBack(std::move(record));
			}

			for (OpenedRecord& record : frame.Broken)
			{
				if (record.WorkspaceName == own_name)
				{
					batch.OpenedRemoves.PushBack(record.StreamPath);
				}

				result.Broken.PushBack(std::move(record));
			}

			return {};
		}));

		CR_TRY(workspace.GetHaveList().Apply(batch));
	}

	return result;
}

} // namespace CR
