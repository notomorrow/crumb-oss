// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/ListOpened.hpp>

#include <Core/Format.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

namespace {

ClientResult<> GatherOpened(Connection& connection, const ListOpenedRequest& request, Array<OpenedRecord>& out_records)
{
	CR_TRY(connection.RequestStream<ListOpenedResponse>(request, [&](ListOpenedResponse&& frame) -> Result<> {
		for (OpenedRecord& record : frame.Files)
		{
			out_records.PushBack(std::move(record));
		}

		return {};
	}));

	return {};
}

} // namespace

ClientResult<Array<OpenedRecord>> ListOpenedFiles(Workspace& workspace, Connection& connection, const ListOpenedOptions& options)
{
	Array<OpenedRecord> records;
	ListOpenedRequest request;
	request.bAllWorkspaces = options.bAllWorkspaces;
	request.bOnlyChange = options.Change.HasValue();
	request.Change = options.Change.HasValue() ? *options.Change : kDefaultPendingChange;

	if (options.Paths.IsEmpty())
	{
		CR_TRY(GatherOpened(connection, request, records));

		if (!options.bAllWorkspaces && !options.Change.HasValue())
		{
			HaveListBatch batch;
			batch.bReplaceOpened = true;

			for (const OpenedRecord& record : records)
			{
				batch.OpenedUpserts.PushBack(ToOpenedRow(record));
			}

			CR_TRY(workspace.GetHaveList().Apply(batch));
		}

		return records;
	}

	CR_TRY_ASSIGN(const Array<String> patterns, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));

	for (size_t start = 0; start < patterns.Size(); start += kMaxPatternsPerRequest)
	{
		request.Patterns.Clear();

		for (size_t index = start; index < std::min(patterns.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(patterns[index]);
		}

		CR_TRY(GatherOpened(connection, request, records));
	}

	return records;
}

ClientResult<> RefreshOpenedCopy(Workspace& workspace, Connection& connection)
{
	ListOpenedOptions options;
	CR_TRY(ListOpenedFiles(workspace, connection, options));

	return {};
}

} // namespace CR
