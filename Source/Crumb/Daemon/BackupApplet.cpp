// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/BackupApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Maintenance/BackupRoot.hpp>

namespace CR::Daemon {

namespace {

Arg<String> gArgBackupRoot("BackupApplet.Root", "", "The server root to back up");
Arg<String> gArgBackupTo("BackupApplet.To", "", "The destination folder to write the backup into");
Arg<bool> gArgBackupJson("BackupApplet.Json", false, "Print backup stats as JSON");

} // namespace

Result<void> BackupApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "backup -Root <folder> -To <folder> [-Json]"));

	if (gArgBackupRoot.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd backup needs -Root <folder>");
	}

	if (gArgBackupTo.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd backup needs -To <folder>");
	}

	CR_TRY_ASSIGN(const BackupStats stats, BackupServerRoot(gArgBackupRoot.Get().View(), gArgBackupTo.Get().View()));

	if (gArgBackupJson.Get())
	{
		JSONObject obj;
		obj.Set("root", gArgBackupRoot.Get());
		obj.Set("to", gArgBackupTo.Get());
		obj.Set("meta_database_bytes", stats.MetaDatabaseBytes);
		obj.Set("small_database_bytes", stats.SmallDatabaseBytes);
		obj.Set("copied_loose_chunks", stats.CopiedLooseChunks);
		obj.Set("skipped_loose_chunks", stats.SkippedLooseChunks);
		obj.Set("copied_loose_bytes", stats.CopiedLooseBytes);

		return File::StandardOutput().Write(Format("{}\n", WriteJSON(JSONValue(std::move(obj)), false)).View());
	}

	return File::StandardOutput().Write(
		Format(
			"Backed up {} to {}.\n"
			"Databases: Meta/Crumb.db ({}), Chunks/Small.db ({}).\n"
			"Loose chunks: {} copied ({}), {} already up to date.\n",
			gArgBackupRoot.Get(),
			gArgBackupTo.Get(),
			FormatDaemonBytes(stats.MetaDatabaseBytes),
			FormatDaemonBytes(stats.SmallDatabaseBytes),
			stats.CopiedLooseChunks,
			FormatDaemonBytes(stats.CopiedLooseBytes),
			stats.SkippedLooseChunks)
			.View());
}

CR_DEFINE_APPLET(BackupApplet)

} // namespace CR::Daemon
