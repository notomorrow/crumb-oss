// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Types.hpp>

namespace CR {


Result<String> GetExecutablePath();


Result<String> GetExecutableFolder();



Result<> LaunchProcess(StringView path, Span<const String> args = {});


Result<> OpenInFileBrowser(StringView path);




enum class EChildProcessOutput : uint8
{
	Capture,
	Console
};



class ChildProcess
{
public:
	ChildProcess() = default;
	~ChildProcess();

	ChildProcess(const ChildProcess&) = delete;
	ChildProcess& operator=(const ChildProcess&) = delete;

	ChildProcess(ChildProcess&& other) noexcept;
	ChildProcess& operator=(ChildProcess&& other) noexcept;

	
	
	static Result<ChildProcess> Start(
		StringView program,
		Span<const String> args = {},
		StringView working_folder = StringView(),
		EChildProcessOutput output = EChildProcessOutput::Capture);

	
	
	bool ReadLine(String& out_line);

	
	Result<int32> Wait();

	
	
	void Kill();

	
	bool IsRunning() const;

private:
	void Reset();
	bool TryPopBufferedLine(String& out_line);

	mutable SpinLock mLock;
	void* mpProcessHandle = nullptr;
	void* mpJobHandle = nullptr;
	void* mpReadPipe = nullptr;
	int64 mProcessId = -1;
	int32 mReadFd = -1;
	String mReadBuffer;
	bool mbEof = false;
	bool mbKilled = false;
};

} // namespace CR
