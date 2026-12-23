// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Applet/Applet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>

namespace CR {

namespace {

Array<const AppletInfo*>& GetAppletRegistry()
{
	static Array<const AppletInfo*> sApplets;

	return sApplets;
}

const AppletInfo* FindAppletIgnoringCase(StringView name)
{
	for (const AppletInfo* info : GetAppletRegistry())
	{
		if (EqualsIgnoreAsciiCase(info->Name, name))
		{
			return info;
		}
	}

	return nullptr;
}

void DescribeApplets(String& out_text)
{
	for (const AppletInfo* info : GetAppletRegistry())
	{
		out_text.Append(Format("  {}\n", info->Name).View());
	}
}

void WriteError(StringView text)
{
	(void)File::StandardError().Write(text);
}

bool IsHelpFlag(StringView arg)
{
	return EqualsIgnoreAsciiCase(arg, "-help") || EqualsIgnoreAsciiCase(arg, "--help");
}

} // namespace

void RegisterApplet(const AppletInfo& info)
{
	GetAppletRegistry().PushBack(&info);
}

const AppletInfo* FindApplet(StringView name)
{
	for (const AppletInfo* info : GetAppletRegistry())
	{
		if (info->Name == name)
		{
			return info;
		}
	}

	if (const AppletInfo* found = FindAppletIgnoringCase(name))
	{
		return found;
	}

	const String with_suffix = Format("{}Applet", name);

	return FindAppletIgnoringCase(with_suffix.View());
}

AppletLaunch PrepareApplet(Span<const String> config_files, int argc, const char* const* argv)
{
	AppletLaunch launch;
	launch.ExitCode = 1;

	if (argc < 2)
	{
		String text("No applet was named. The applets are:\n");
		DescribeApplets(text);
		WriteError(text.View());

		return launch;
	}

	const StringView name(argv[1]);
	const AppletInfo* info = FindApplet(name);

	if (info == nullptr)
	{
		String text = Format("No applet is named {}. The applets are:\n", name);
		DescribeApplets(text);
		WriteError(text.View());

		return launch;
	}

	const StringView applet_name = info->Name;

	for (int index = 2; index < argc; ++index)
	{
		if (IsHelpFlag(StringView(argv[index])))
		{
			String text = Format("{} takes these arguments:\n", GetAppletCommandName(applet_name));
			DescribeAppletArgs(applet_name, text);
			(void)File::StandardOutput().Write(text.View());
			launch.ExitCode = 0;

			return launch;
		}
	}

	const Result<void> merged = MergeArgs(config_files, argc - 1, argv + 1, applet_name);

	if (!merged)
	{
		WriteError(Format("{}\n", merged.error().Message()).View());

		return launch;
	}

	launch.pApplet = info;
	launch.ExitCode = 0;

	return launch;
}

int RunPreparedApplet(const AppletInfo& info, TaskSystem* tasks)
{
	UniquePtr<Applet> applet = info.pCreate();
	applet->mpTasks = tasks;
	const Result<void> result = applet->Run();

	if (!result)
	{
		WriteError(Format("{} failed: {}\n", info.Name, result.error().Message()).View());

		return 1;
	}

	return 0;
}

int RunApplet(Span<const String> config_files, int argc, const char* const* argv)
{
	const AppletLaunch launch = PrepareApplet(config_files, argc, argv);

	if (launch.pApplet == nullptr)
	{
		return launch.ExitCode;
	}

	return RunPreparedApplet(*launch.pApplet);
}

int FindAppletFlag(int argc, const char* const* argv)
{
	for (int index = 1; index + 1 < argc; ++index)
	{
		if (EqualsIgnoreAsciiCase(StringView(argv[index]), "-applet"))
		{
			return index + 1;
		}
	}

	return 0;
}

Array<const char*> MakeAppletArgv(int argc, const char* const* argv, int applet_index)
{
	Array<const char*> applet_argv;
	applet_argv.PushBack(argv[applet_index - 1]);
	applet_argv.PushBack(argv[applet_index]);

	for (int index = 1; index < applet_index - 1; ++index)
	{
		applet_argv.PushBack(argv[index]);
	}

	for (int index = applet_index + 1; index < argc; ++index)
	{
		applet_argv.PushBack(argv[index]);
	}

	return applet_argv;
}

} // namespace CR
