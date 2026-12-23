// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/ObliterateApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Maintenance/ObliteratePath.hpp>

#include <cstdio>

namespace CR::Daemon {

namespace {

constexpr StringView kObliterateUsage =
	"obliterate <path> -Root <folder> [-Stream <stream>] [-Preview] [-Yes] [-Json]";

Arg<String> gArgObliterateRoot("ObliterateApplet.Root", "", "The server root to obliterate from");
Arg<String> gArgObliterateStream("ObliterateApplet.Stream", "", "Stream root (//Depot/Stream) when <path> is stream-relative");
Arg<bool> gArgObliteratePreview("ObliterateApplet.Preview", false, "Show what would be obliterated without changing anything");
Arg<bool> gArgObliterateYes("ObliterateApplet.Yes", false, "Skip the confirmation prompt");
Arg<bool> gArgObliterateJson("ObliterateApplet.Json", false, "Print obliterate output as JSON lines");

bool HasAnythingToObliterate(const ObliterateResult& result)
{
	return !result.Files.IsEmpty() || result.NumOpenedRemoved > 0 || result.NumLocksRemoved > 0 ||
	       result.NumShelvedRemoved > 0 || result.NumPlansRemoved > 0;
}

String FormatObliterateOutput(const ObliterateResult& result, bool json)
{
	String output;
	const StringView state = result.bPreview ? StringView("preview") : StringView("obliterated");

	for (const ObliteratedFile& file : result.Files)
	{
		if (json)
		{
			JSONObject obj;
			obj.Set("state", state);
			obj.Set("path", file.DepotPath);
			obj.Set("revisions", file.NumRevisions);
			output.Append(WriteJSON(JSONValue(std::move(obj)), false).View());
			output.Append('\n');
		}
		else
		{
			output.Append(Format("{} {} ({} revision(s))\n", state, file.DepotPath, file.NumRevisions).View());
		}
	}

	if (json)
	{
		JSONObject summary;
		summary.Set("preview", result.bPreview);
		summary.Set("pattern", result.Pattern);
		summary.Set("files", result.Files.Size());
		summary.Set("revisions", result.NumRevisions);
		summary.Set("changes_removed", result.NumChangesRemoved);
		summary.Set("opened_removed", result.NumOpenedRemoved);
		summary.Set("locks_removed", result.NumLocksRemoved);
		summary.Set("shelved_removed", result.NumShelvedRemoved);
		summary.Set("plans_removed", result.NumPlansRemoved);
		summary.Set("integrations_removed", result.NumIntegrationsRemoved);
		output.Append(WriteJSON(JSONValue(std::move(summary)), false).View());
		output.Append('\n');
	}
	else if (!HasAnythingToObliterate(result))
	{
		output.Append(Format("Nothing matched {}.\n", result.Pattern).View());
	}
	else
	{
		const StringView verb = result.bPreview ? StringView("Would obliterate") : StringView("Obliterated");
		output.Append(
			Format(
				"{} {} file(s), {} revision(s), {} empty change(s), {} opened entry(ies), {} lock(s), {} shelved file(s).\n",
				verb,
				result.Files.Size(),
				result.NumRevisions,
				result.NumChangesRemoved,
				result.NumOpenedRemoved,
				result.NumLocksRemoved,
				result.NumShelvedRemoved)
				.View());

		if (!result.bPreview)
		{
			output.Append("Run 'crumbd gc' to reclaim unreferenced chunk storage.\n");
		}
	}

	return output;
}

bool ConfirmObliterate(const ObliterateResult& preview)
{
	(void)File::StandardError().Write(
		Format(
			"About to permanently obliterate {} file(s) ({} revision(s)) matching {}.\n"
			"This removes history for good and cannot be undone. Type 'yes' to confirm: ",
			preview.Files.Size(),
			preview.NumRevisions,
			preview.Pattern)
			.View());
	(void)File::StandardError().Flush();

	char buffer[128] = {};

	if (std::fgets(buffer, sizeof(buffer), stdin) == nullptr)
	{
		return false;
	}

	return StringView(buffer).Trimmed() == "yes";
}

} // namespace

Result<void> ObliterateApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(1, kObliterateUsage));
	CR_TRY_ASSIGN(const StringView path, GetPositionalWord(0, kObliterateUsage));

	if (gArgObliterateRoot.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd obliterate needs -Root <folder>");
	}

	ObliterateOptions options;
	options.Path = String(path);
	options.Stream = gArgObliterateStream.Get();
	options.bPreview = true;

	CR_TRY_ASSIGN(const ObliterateResult preview, ObliterateServerPath(gArgObliterateRoot.Get().View(), options));

	if (gArgObliteratePreview.Get() || !HasAnythingToObliterate(preview))
	{
		ObliterateResult display = preview;
		display.bPreview = gArgObliteratePreview.Get();

		return File::StandardOutput().Write(FormatObliterateOutput(display, gArgObliterateJson.Get()).View());
	}

	if (!gArgObliterateYes.Get() && !ConfirmObliterate(preview))
	{
		return CR_MAKE_ERROR("Obliterate cancelled");
	}

	options.bPreview = false;
	CR_TRY_ASSIGN(const ObliterateResult result, ObliterateServerPath(gArgObliterateRoot.Get().View(), options));

	return File::StandardOutput().Write(FormatObliterateOutput(result, gArgObliterateJson.Get()).View());
}

CR_DEFINE_APPLET(ObliterateApplet)

} // namespace CR::Daemon
