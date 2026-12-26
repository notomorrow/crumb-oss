// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/VerifyApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Maintenance/VerifyRoot.hpp>

namespace CR::Daemon {

namespace {

Arg<String> gArgVerifyRoot("VerifyApplet.Root", "", "The server root to verify");
Arg<bool> gArgVerifyJson("VerifyApplet.Json", false, "Print verification output as JSON lines");

StringView IssueKindName(EVerifyIssueKind kind)
{
	switch (kind)
	{
	case EVerifyIssueKind::Database:
		return "database";
	case EVerifyIssueKind::BadChunk:
		return "bad-chunk";
	case EVerifyIssueKind::MissingContent:
		return "missing-content";
	case EVerifyIssueKind::UnverifiedContent:
		return "unverified-content";
	case EVerifyIssueKind::IncompleteContent:
		return "incomplete-content";
	case EVerifyIssueKind::MissingChunk:
		return "missing-chunk";
	}

	return "error";
}

} // namespace

Result<void> VerifyApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "verify -Root <folder> [-Json]"));

	if (gArgVerifyRoot.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd verify needs -Root <folder>");
	}

	const bool json = gArgVerifyJson.Get();
	String output;

	CR_TRY_ASSIGN(
		const VerifyStats stats,
		VerifyServerRoot(
			gArgVerifyRoot.Get().View(),
			[&](const VerifyIssue& issue) {
				if (json)
				{
					JSONObject obj;
					obj.Set("state", IssueKindName(issue.Kind));
					obj.Set("path", issue.Target);
					obj.Set("detail", issue.Detail);
					output.Append(WriteJSON(JSONValue(std::move(obj)), false).View());
					output.Append('\n');
				}
				else
				{
					output.Append(Format("{} {} {}\n", IssueKindName(issue.Kind), issue.Target, issue.Detail).View());
				}
			},
			GetTaskSystem()));

	if (json)
	{
		JSONObject summary;
		summary.Set("state", stats.TotalIssues() == 0 ? "ok" : "failed");
		summary.Set("chunks_verified", stats.ChunksVerified);
		summary.Set("stored_bytes", stats.StoredBytes);
		summary.Set("contents_checked", stats.ContentsChecked);
		summary.Set("bad_chunks", stats.BadChunks);
		summary.Set("broken_contents", stats.BrokenContents);
		summary.Set("database_issues", stats.DatabaseIssues);
		output.Append(WriteJSON(JSONValue(std::move(summary)), false).View());
		output.Append('\n');
	}
	else
	{
		output.Append(
			Format(
				"Verified {} chunks ({}) and {} contents: {} issue(s).\n",
				stats.ChunksVerified,
				FormatDaemonBytes(stats.StoredBytes),
				stats.ContentsChecked,
				stats.TotalIssues())
				.View());
	}

	CR_TRY(File::StandardOutput().Write(output.View()));

	if (stats.TotalIssues() > 0)
	{
		return CR_MAKE_ERROR("Verification failed with {} issue(s)", stats.TotalIssues());
	}

	return {};
}

CR_DEFINE_APPLET(VerifyApplet)

} // namespace CR::Daemon
