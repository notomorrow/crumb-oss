// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/ReportApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Maintenance/ServerReport.hpp>

namespace CR::Daemon {

namespace {

Arg<String> gArgReportRoot("ReportApplet.Root", "", "The server root to report on");
Arg<int32> gArgReportShelfDays("ReportApplet.ShelfDays", 7, "Report shelves at least this many days old (0 for all)");
Arg<int32> gArgReportLockHours("ReportApplet.LockHours", 24, "Report locks held at least this many hours (0 for all)");
Arg<bool> gArgReportJson("ReportApplet.Json", false, "Print the report as JSON");

String FormatReportJson(const ServerReport& report)
{
	JSONObject root;
	root.Set("server_id", report.ServerId.ToString());
	root.Set("generated_time", report.GeneratedTime);
	root.Set("latest_change", static_cast<uint64>(report.LatestChange));
	root.Set("depots", report.NumDepots);
	root.Set("streams", report.NumStreams);
	root.Set("users", report.NumUsers);
	root.Set("active_users", report.NumActiveUsers);
	root.Set("workspaces", report.NumWorkspaces);
	root.Set("total_contents", report.TotalContents);
	root.Set("total_content_bytes", report.TotalContentBytes);
	root.Set("total_chunks", report.TotalChunks);
	root.Set("uncompressed_chunk_bytes", report.UncompressedChunkBytes);
	root.Set("stored_chunk_bytes", report.StoredChunkBytes);
	root.Set("staged_chunks", report.StagedChunks);
	root.Set("staged_chunk_bytes", report.StagedChunkBytes);
	root.Set("total_shelves", report.TotalShelves);
	root.Set("total_locks", report.TotalLocks);

	JSONArray streams;

	for (const StreamSizeReport& s : report.Streams)
	{
		JSONObject obj;
		obj.Set("stream", s.StreamRoot);
		obj.Set("state", s.State == EStreamState::Open ? "Open" : "Closed");
		obj.Set("live_files", s.LiveFiles);
		obj.Set("head_bytes", s.HeadBytes);
		obj.Set("total_revisions", s.TotalRevisions);
		obj.Set("pruned_revisions", s.PrunedRevisions);
		obj.Set("revision_bytes", s.RevisionBytes);
		obj.Set("unique_contents", s.UniqueContents);
		obj.Set("unique_bytes", s.UniqueBytes);
		streams.PushBack(JSONValue(std::move(obj)));
	}

	root.Set("by_stream", std::move(streams));

	JSONArray types;

	for (const TypeSizeReport& t : report.Types)
	{
		JSONObject obj;
		obj.Set("type", t.Type.ToString());
		obj.Set("live_files", t.LiveFiles);
		obj.Set("head_bytes", t.HeadBytes);
		obj.Set("total_revisions", t.TotalRevisions);
		obj.Set("revision_bytes", t.RevisionBytes);
		types.PushBack(JSONValue(std::move(obj)));
	}

	root.Set("by_type", std::move(types));

	JSONArray shelves;

	for (const OldShelfReport& sh : report.OldShelves)
	{
		JSONObject obj;
		obj.Set("change", Format("p{}", static_cast<uint64>(sh.Change)));
		obj.Set("stream", sh.StreamRoot);
		obj.Set("owner", sh.OwnerName);
		obj.Set("workspace", sh.WorkspaceName);
		obj.Set("description", sh.Description);
		obj.Set("time", sh.Time);
		obj.Set("age_seconds", sh.AgeSeconds);
		obj.Set("files", sh.NumFiles);
		obj.Set("bytes", sh.TotalBytes);
		shelves.PushBack(JSONValue(std::move(obj)));
	}

	root.Set("old_shelves", std::move(shelves));

	JSONArray locks;

	for (const LongLockReport& lock : report.LongLocks)
	{
		JSONObject obj;
		obj.Set("path", lock.DepotPath);
		obj.Set("workspace", lock.WorkspaceName);
		obj.Set("user", lock.UserName);
		obj.Set("time", lock.Time);
		obj.Set("age_seconds", lock.AgeSeconds);
		locks.PushBack(JSONValue(std::move(obj)));
	}

	root.Set("long_locks", std::move(locks));

	return Format("{}\n", WriteJSON(JSONValue(std::move(root)), false));
}

String FormatReportText(const ServerReport& report, uint64 shelf_days, uint64 lock_hours)
{
	String out;
	out.Append(
		Format(
			"Server {}\n"
			"  Latest change : {}\n"
			"  Depots/Streams: {} / {}\n"
			"  Users         : {} ({} active), {} workspace(s)\n"
			"  Storage       : {} content(s) ({}), {} chunk(s) ({} stored / {} uncompressed)\n"
			"  Staged        : {} chunk(s) ({})\n"
			"  Active        : {} shelf(ves), {} lock(s)\n",
			report.ServerId,
			report.LatestChange,
			report.NumDepots,
			report.NumStreams,
			report.NumUsers,
			report.NumActiveUsers,
			report.NumWorkspaces,
			report.TotalContents,
			FormatDaemonBytes(report.TotalContentBytes),
			report.TotalChunks,
			FormatDaemonBytes(report.StoredChunkBytes),
			FormatDaemonBytes(report.UncompressedChunkBytes),
			report.StagedChunks,
			FormatDaemonBytes(report.StagedChunkBytes),
			report.TotalShelves,
			report.TotalLocks)
			.View());

	out.Append("\nSizes by stream:\n");

	if (report.Streams.IsEmpty())
	{
		out.Append("  (none)\n");
	}
	else
	{
		for (const StreamSizeReport& s : report.Streams)
		{
			out.Append(
				Format(
					"  {} ({}): {} live file(s) ({}), {} revision(s) ({} unique, {} logical, {} pruned)\n",
					s.StreamRoot,
					s.State == EStreamState::Open ? "Open" : "Closed",
					s.LiveFiles,
					FormatDaemonBytes(s.HeadBytes),
					s.TotalRevisions,
					FormatDaemonBytes(s.UniqueBytes),
					FormatDaemonBytes(s.RevisionBytes),
					s.PrunedRevisions)
					.View());
		}
	}

	out.Append("\nSizes by type:\n");

	if (report.Types.IsEmpty())
	{
		out.Append("  (none)\n");
	}
	else
	{
		for (const TypeSizeReport& t : report.Types)
		{
			out.Append(
				Format(
					"  {}: {} live file(s) ({}), {} revision(s) ({})\n",
					t.Type,
					t.LiveFiles,
					FormatDaemonBytes(t.HeadBytes),
					t.TotalRevisions,
					FormatDaemonBytes(t.RevisionBytes))
					.View());
		}
	}

	if (shelf_days == 0)
	{
		out.Append("\nShelves:\n");
	}
	else
	{
		out.Append(Format("\nOld shelves (>= {} day(s)):\n", shelf_days).View());
	}

	if (report.OldShelves.IsEmpty())
	{
		out.Append("  (none)\n");
	}
	else
	{
		for (const OldShelfReport& sh : report.OldShelves)
		{
			out.Append(
				Format(
					"  p{} {} by {} ({}) - {} file(s) ({}), age {}\n",
					static_cast<uint64>(sh.Change),
					sh.StreamRoot,
					sh.OwnerName,
					sh.WorkspaceName,
					sh.NumFiles,
					FormatDaemonBytes(sh.TotalBytes),
					FormatDaemonDuration(sh.AgeSeconds))
					.View());
		}
	}

	if (lock_hours == 0)
	{
		out.Append("\nLocks:\n");
	}
	else
	{
		out.Append(Format("\nLong-held locks (>= {} hour(s)):\n", lock_hours).View());
	}

	if (report.LongLocks.IsEmpty())
	{
		out.Append("  (none)\n");
	}
	else
	{
		for (const LongLockReport& lock : report.LongLocks)
		{
			out.Append(
				Format(
					"  {} held by {} ({}), age {}\n",
					lock.DepotPath,
					lock.UserName,
					lock.WorkspaceName,
					FormatDaemonDuration(lock.AgeSeconds))
					.View());
		}
	}

	return out;
}

} // namespace

Result<void> ReportApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "report -Root <folder> [-ShelfDays <n>] [-LockHours <n>] [-Json]"));

	if (gArgReportRoot.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd report needs -Root <folder>");
	}

	if (gArgReportShelfDays.Get() < 0)
	{
		return CR_MAKE_ERROR("-ShelfDays cannot be negative");
	}

	if (gArgReportLockHours.Get() < 0)
	{
		return CR_MAKE_ERROR("-LockHours cannot be negative");
	}

	const uint64 shelf_days = static_cast<uint64>(gArgReportShelfDays.Get());
	const uint64 lock_hours = static_cast<uint64>(gArgReportLockHours.Get());

	ServerReportOptions options;
	options.OldShelfSeconds = shelf_days * 24ull * 60 * 60;
	options.LongLockSeconds = lock_hours * 60ull * 60;

	CR_TRY_ASSIGN(const ServerReport report, GenerateServerReport(gArgReportRoot.Get().View(), options));

	const String output =
		gArgReportJson.Get() ? FormatReportJson(report) : FormatReportText(report, shelf_days, lock_hours);

	return File::StandardOutput().Write(output.View());
}

CR_DEFINE_APPLET(ReportApplet)

} // namespace CR::Daemon
