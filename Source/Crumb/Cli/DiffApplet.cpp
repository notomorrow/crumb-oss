// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/DiffApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/DiffFiles.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgDiffAgainst("Diff.Against", "", "The revision to compare with, such as @1204, @p31, #3, #head or #have");
Arg<uint32> gArgDiffContext("Diff.Context", 3, "Unchanged lines shown around each change");

} // namespace

Result<void> DiffApplet::Run()
{
	const Array<String> words = GetPositionalWords();
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	const String against = gArgDiffAgainst.Get();
	DiffOptions options;
	options.Paths = Span<const String>(words.Data(), words.Size());
	options.CurrentFolder = current.View();
	options.Against = against.View();
	options.ContextLines = static_cast<size_t>(gArgDiffContext.Get());
	options.pTasks = GetTaskSystem();
	ClientResult<DiffFilesResult> diffed = DiffFiles(workspace, connection, options, [](StringView text) -> Result<> {
		return WriteOutput(text);
	});
	Result<> flushed = File::StandardOutput().Flush();
	CR_TRY(FromClient(std::move(diffed)).transform([](const DiffFilesResult&) {}));

	return flushed;
}

CR_DEFINE_APPLET(DiffApplet)

} // namespace CR::Cli
