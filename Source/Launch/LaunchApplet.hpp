// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Applet/Applet.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/IO/WidePath.hpp>
#include <Core/Macros.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Threads/ThreadId.hpp>

#include <algorithm>

namespace CR {

inline TaskSystemDesc MakeCommandTaskSystemDesc()
{
	const uint32 hardware = GetHardwareThreadCount();
	TaskSystemDesc desc;
	desc.NumForegroundWorkers = std::clamp(hardware > 1 ? hardware - 1 : 1u, 2u, 16u);
	desc.NumBackgroundWorkers = 1;
	desc.NumPriorityWorkers = 1;

	return desc;
}

inline int LaunchApplet(int argc, const char* const* argv)
{
	SetCurrentThreadId(gTIDMain);

	const AppletLaunch launch = PrepareApplet({}, argc, argv);

	if (launch.pApplet == nullptr)
	{
		return launch.ExitCode;
	}

	TaskSystem tasks(MakeCommandTaskSystemDesc());

	const int result = RunPreparedApplet(*launch.pApplet, &tasks);

	tasks.Stop();

	return result;
}

#if CR_PLATFORM_WINDOWS
#	include <cwchar>

inline int LaunchAppletWide(int argc, wchar_t** argv)
{
	Array<String> storage;
	storage.Reserve(static_cast<size_t>(argc));

	for (int index = 0; index < argc; ++index)
	{
		const wchar_t* wide = argv[index];
		const size_t length = wide != nullptr ? std::wcslen(wide) : 0;
		Result<String> converted = WideToUtf8(Span<const wchar_t>(wide, length));
		storage.PushBack(converted ? std::move(*converted) : String());
	}

	Array<const char*> pointers;
	pointers.Reserve(storage.Size());

	for (const String& arg : storage)
	{
		pointers.PushBack(arg.CStr());
	}

	return LaunchApplet(argc, pointers.Data());
}
#endif

} // namespace CR
