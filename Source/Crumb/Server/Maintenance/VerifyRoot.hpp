// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

namespace CR {

class ChunkStore;
class Depot;
class TaskSystem;

CR_DECLARE_ENUM_TYPED(
	EVerifyIssueKind,
	uint8,
	Database = 0,
	BadChunk = 1,
	MissingContent = 2,
	UnverifiedContent = 3,
	IncompleteContent = 4,
	MissingChunk = 5);

struct VerifyIssue
{
	EVerifyIssueKind Kind = EVerifyIssueKind::Database;
	String Target;
	String Detail;
};

struct VerifyStats
{
	uint64 ChunksVerified = 0;
	uint64 StoredBytes = 0;
	uint64 ContentsChecked = 0;
	uint64 BadChunks = 0;
	uint64 BrokenContents = 0;
	uint64 DatabaseIssues = 0;

	uint64 TotalIssues() const
	{
		return BadChunks + BrokenContents + DatabaseIssues;
	}
};

using VerifyIssueCallback = FunctionRef<void(const VerifyIssue& issue)>;

Result<VerifyStats> VerifyServerRoot(
	Depot& depot,
	ChunkStore& store,
	VerifyIssueCallback on_issue = nullptr,
	TaskSystem* tasks = nullptr);

Result<VerifyStats> VerifyServerRoot(
	StringView root,
	VerifyIssueCallback on_issue = nullptr,
	TaskSystem* tasks = nullptr);

} // namespace CR
