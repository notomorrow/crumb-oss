// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/GcApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Maintenance/GarbageCollect.hpp>

namespace CR::Daemon {

namespace {

Arg<String> gArgGcRoot("GcApplet.Root", "", "The server root to collect garbage on");
Arg<bool> gArgGcPreview("GcApplet.Preview", false, "Show what would be removed without changing anything");
Arg<bool> gArgGcJson("GcApplet.Json", false, "Print garbage collection stats as JSON");

} // namespace

Result<void> GcApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "gc -Root <folder> [-Preview] [-Json]"));

	if (gArgGcRoot.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd gc needs -Root <folder>");
	}

	GarbageCollectOptions options;
	options.bPreview = gArgGcPreview.Get();

	CR_TRY_ASSIGN(const GarbageCollectStats stats, RunGarbageCollection(gArgGcRoot.Get().View(), options));

	if (gArgGcJson.Get())
	{
		JSONObject obj;
		obj.Set("preview", stats.bPreview);
		obj.Set("pruned_revisions", stats.PrunedRevisions);
		obj.Set("removed_stale_plans", stats.RemovedStalePlans);
		obj.Set("removed_contents", stats.RemovedContents);
		obj.Set("removed_chunks", stats.RemovedChunks);
		obj.Set("reclaimed_bytes", stats.ReclaimedBytes);
		obj.Set("removed_temp_files", stats.RemovedTempFiles);
		obj.Set("removed_expired_tokens", stats.RemovedExpiredTokens);
		obj.Set("live_contents", stats.LiveContents);
		obj.Set("live_chunks", stats.LiveChunks);

		return File::StandardOutput().Write(Format("{}\n", WriteJSON(JSONValue(std::move(obj)), false)).View());
	}

	const StringView verb = stats.bPreview ? StringView("Would remove") : StringView("Removed");
	const StringView prune_verb = stats.bPreview ? StringView("Would prune") : StringView("Pruned");
	String output;

	if (stats.PrunedRevisions > 0)
	{
		output.Append(Format("{} {} KeepHead revision(s).\n", prune_verb, stats.PrunedRevisions).View());
	}

	output.Append(
		Format(
			"{} {} chunk(s) ({}), {} content(s), {} stale plan(s), {} expired token(s), {} temporary file(s).\n"
			"Remaining live: {} content(s), {} chunk(s).\n",
			verb,
			stats.RemovedChunks,
			FormatDaemonBytes(stats.ReclaimedBytes),
			stats.RemovedContents,
			stats.RemovedStalePlans,
			stats.RemovedExpiredTokens,
			stats.RemovedTempFiles,
			stats.LiveContents,
			stats.LiveChunks)
			.View());

	return File::StandardOutput().Write(output.View());
}

CR_DEFINE_APPLET(GcApplet)

} // namespace CR::Daemon
