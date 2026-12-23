// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/MergeApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Streams.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgMergeFrom("MergeApplet.From", "", "Source stream to merge from, e.g. //Depot/Main[@change]");
Arg<String> gArgMergeChange("MergeApplet.Change", "", "Target pending change, p31 or default");
Arg<bool> gArgMergePreview("MergeApplet.Preview", false, "Shows what would be merged without opening files");
Arg<bool> gArgMergeJson("MergeApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> MergeApplet::Run()
{
	if (gArgMergeFrom.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb merge -From <//Depot/Stream>[@change] [-Change p31|default] [-Preview] [-Json]");
	}

	StringView source = gArgMergeFrom.Get().View();
	ChangeId at_change = kHeadChange;
	if (const size_t at = source.FindLast('@'); at != kInvalidIndex)
	{
		CR_TRY_ASSIGN(at_change, ParseChangeNumber(source.Substring(at)));
		source = source.Substring(0, at);
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	StreamMergeOptions options;
	options.SourceStream = String(source);
	options.AtChange = at_change;
	options.bPreview = gArgMergePreview.Get();
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = GetTaskSystem();

	if (!gArgMergeChange.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.TargetChange, ParsePendingChangeId(gArgMergeChange.Get().View()));
	}

	CR_TRY_ASSIGN(const StreamMergeResult result, FromClient(MergeStream(workspace, connection, options)));

	Array<OutputLine> lines;
	lines.Reserve(result.Entries.Size() + 1);

	for (const StreamMergeEntry& entry : result.Entries)
	{
		lines.PushBack(OutputLine{entry.Action, entry.StreamPath, entry.Detail});
	}

	if (result.Entries.IsEmpty())
	{
		lines.PushBack(OutputLine{
			String("up-to-date"),
			result.SourceStream,
			Format("already matches at @{}", static_cast<uint64>(result.SourceChange))});
	}

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgMergeJson.Get());
}

CR_DEFINE_APPLET(MergeApplet)

} // namespace CR::Cli
