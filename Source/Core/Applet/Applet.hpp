// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Result.hpp>

namespace CR {

class TaskSystem;

class Applet
{
public:
	virtual ~Applet() = default;

	virtual Result<void> Run() = 0;

	CR_FORCEINLINE TaskSystem* GetTaskSystem() const
	{
		return mpTasks;
	}

private:
	friend int RunPreparedApplet(const struct AppletInfo& info, TaskSystem* tasks);

	TaskSystem* mpTasks = nullptr;
};

struct AppletInfo
{
	StringView Name;
	UniquePtr<Applet> (*pCreate)() = nullptr;
};

template <typename T>
struct AppletTag
{
};

template <typename T>
const AppletInfo& GetAppletInfo()
{
	return AppletInfoLookup(AppletTag<T>());
}

void RegisterApplet(const AppletInfo& info);

struct AppletRegistrar
{
	explicit AppletRegistrar(const AppletInfo& info)
	{
		RegisterApplet(info);
	}
};

const AppletInfo* FindApplet(StringView name);

struct AppletLaunch
{
	const AppletInfo* pApplet = nullptr;
	int ExitCode = 0;
};

AppletLaunch PrepareApplet(Span<const String> config_files, int argc, const char* const* argv);

int RunPreparedApplet(const AppletInfo& info, TaskSystem* tasks = nullptr);

int RunApplet(Span<const String> config_files, int argc, const char* const* argv);

int FindAppletFlag(int argc, const char* const* argv);

Array<const char*> MakeAppletArgv(int argc, const char* const* argv, int applet_index);

} // namespace CR

#define CR_DECLARE_APPLET(type) const ::CR::AppletInfo& AppletInfoLookup(::CR::AppletTag<type>);

#define CR_DEFINE_APPLET(type)                                                                           \
	const ::CR::AppletInfo& AppletInfoLookup(::CR::AppletTag<type>)                                      \
	{                                                                                                    \
		static const ::CR::AppletInfo sInfo{                                                             \
			#type,                                                                                       \
			[]() -> ::CR::UniquePtr<::CR::Applet> { return ::CR::MakeUnique<type>(); }};                 \
		return sInfo;                                                                                    \
	}                                                                                                    \
	namespace {                                                                                          \
	const ::CR::AppletRegistrar gRegister##type(AppletInfoLookup(::CR::AppletTag<type>()));              \
	}
