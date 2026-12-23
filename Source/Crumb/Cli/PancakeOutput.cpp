// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/PancakeOutput.hpp>

#include <Core/Format.hpp>
#include <Core/Json/JSON.hpp>

#include <utility>

namespace CR::Cli {

namespace {

String FormatPancakeName(StringView stack, StringView version)
{
	return Format("{}@{}", stack, version);
}

StringView GetProgressWord(EPancakeProgress kind)
{
	switch (kind)
	{
	case EPancakeProgress::Wait:
		return "waiting";
	case EPancakeProgress::Fetch:
		return "fetching";
	case EPancakeProgress::Step:
		return "running";
	case EPancakeProgress::Output:
		return "output";
	}

	return "unknown";
}

} // namespace

OutputLine DescribeStack(const StackRecord& stack, StringView state)
{
	String detail = stack.TopVersion.IsEmpty()
	                    ? Format("{} with no pancakes", stack.Stream)
	                    : Format("{} at {}, change {}", stack.Stream, stack.TopVersion, stack.TopChange);

	return OutputLine{String(state), stack.Name, std::move(detail)};
}

OutputLine DescribePancake(const PancakeRecord& pancake, StringView state)
{
	String detail = Format("change {} by {} on {}", pancake.Change, pancake.UserName, FormatUtcTime(pancake.Time));

	if (const StringView title = FirstLine(pancake.Notes.View()); !title.IsEmpty())
	{
		detail.Append(Format(": {}", title).View());
	}

	return OutputLine{String(state), FormatPancakeName(pancake.Stack.View(), pancake.Version.View()), std::move(detail)};
}

String FormatPancakeJson(const PancakeRecord& pancake, StringView state, StringView installed_version)
{
	JSONObject object;
	object.Set("state", JSONValue(state));
	object.Set("stack", JSONValue(pancake.Stack.View()));
	object.Set("version", JSONValue(pancake.Version.View()));
	object.Set("number", JSONValue(static_cast<float64>(pancake.Number)));
	object.Set("change", JSONValue(static_cast<float64>(static_cast<uint64>(pancake.Change))));
	object.Set("stream", JSONValue(pancake.Stream.View()));
	object.Set("user", JSONValue(pancake.UserName.View()));
	object.Set("time", JSONValue(static_cast<float64>(pancake.Time)));
	object.Set("withdrawn", JSONValue(pancake.bWithdrawn));
	object.Set("notes", JSONValue(pancake.Notes.View()));

	if (!installed_version.IsEmpty())
	{
		object.Set("installed", JSONValue(installed_version));
	}

	String text = WriteJSON(JSONValue(std::move(object)));
	text.Append("\n");

	return text;
}

String FormatPancakeProgress(EPancakeProgress kind, StringView text, bool json)
{
	if (json)
	{
		return FormatOutputLineJson(OutputLine{String(GetProgressWord(kind)), String(text), String()});
	}

	return kind == EPancakeProgress::Output
			   ? Format("{}\n", text)
			   : FormatOutputLine(OutputLine{String(GetProgressWord(kind)), String(text), String()});
}

OutputLine DescribeBuiltPancake(const BuiltPancake& built)
{
	return OutputLine{
		String(built.bAlreadyBuilt ? "ready" : "built"),
		FormatPancakeName(built.Pancake.Stack.View(), built.Pancake.Version.View()),
		Format("{} file(s) in {}", built.Pancake.Files.Size(), built.Folder)};
}

Array<OutputLine> DescribeInstalledPancake(const InstallPancakeResult& installed, StringView folder)
{
	Array<OutputLine> lines;
	String detail = Format("in {}", folder);

	if (installed.NumCarriedOver > 0)
	{
		detail.Append(Format(", keeping {} other file(s) there", installed.NumCarriedOver).View());
	}

	lines.PushBack(OutputLine{String("installed"), FormatPancakeName(installed.Pancake.Stack.View(), installed.Pancake.Version.View()), std::move(detail)});

	if (!installed.LeftBehind.IsEmpty())
	{
		lines.PushBack(OutputLine{String("left"), installed.LeftBehind, String("the old files, which are cleared on the next install")});
	}

	return lines;
}

} // namespace CR::Cli
