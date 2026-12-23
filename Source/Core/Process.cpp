// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Process.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Threads/LockGuard.hpp>

#if CR_PLATFORM_WINDOWS
#	include <Core/IO/WidePath.hpp>

#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <Windows.h>
#	include <shellapi.h>
#else
#	include <cerrno>
#	include <csignal>
#	include <cstring>
#	include <fcntl.h>
#	include <limits.h>
#	include <spawn.h>
#	include <sys/wait.h>
#	include <time.h>
#	include <unistd.h>
#	if CR_PLATFORM_MACOS
#		include <mach-o/dyld.h>
#	endif
#endif

namespace CR {

namespace {

constexpr size_t kReadChunkBytes = 4096;

bool HasPathSeparator(StringView path)
{
	for (const char ch : path)
	{
		if (ch == '/' || ch == '\\')
		{
			return true;
		}
	}

	return false;
}

#if CR_PLATFORM_WINDOWS
bool NeedsWindowsQuoting(StringView text)
{
	if (text.IsEmpty())
	{
		return true;
	}

	for (const char ch : text)
	{
		if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\v' || ch == '"')
		{
			return true;
		}
	}

	return false;
}

void AppendQuotedArgument(String& command_line, StringView text)
{
	if (!command_line.IsEmpty())
	{
		command_line += ' ';
	}

	if (!NeedsWindowsQuoting(text))
	{
		command_line += text;

		return;
	}

	command_line += '"';

	for (size_t index = 0; index < text.Size(); ++index)
	{
		size_t backslashes = 0;

		while (index < text.Size() && text[index] == '\\')
		{
			++backslashes;
			++index;
		}

		if (index == text.Size())
		{
			for (size_t count = 0; count < backslashes * 2; ++count)
			{
				command_line += '\\';
			}

			break;
		}

		if (text[index] == '"')
		{
			for (size_t count = 0; count < backslashes * 2 + 1; ++count)
			{
				command_line += '\\';
			}

			command_line += '"';
		}
		else
		{
			for (size_t count = 0; count < backslashes; ++count)
			{
				command_line += '\\';
			}

			command_line += text[index];
		}
	}

	command_line += '"';
}

String BuildWindowsCommandLine(StringView program, Span<const String> args)
{
	String native_program;

	for (const char character : program)
	{
		native_program += character == '/' ? '\\' : character;
	}

	String command_line;
	AppendQuotedArgument(command_line, native_program.View());

	for (const String& arg : args)
	{
		AppendQuotedArgument(command_line, arg.View());
	}

	return command_line;
}

void CloseWindowsHandle(void*& handle)
{
	if (handle != nullptr)
	{
		CloseHandle(static_cast<HANDLE>(handle));
		handle = nullptr;
	}
}
#else
void ClosePosixFd(int32& fd)
{
	if (fd >= 0)
	{
		close(fd);
		fd = -1;
	}
}

void SetCloseOnExec(int fd)
{
	const int flags = fcntl(fd, F_GETFD);

	if (flags >= 0)
	{
		(void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
	}
}

void CloseInheritedDescriptors(int keep_fd)
{
	long max_fd = sysconf(_SC_OPEN_MAX);

	if (max_fd < 0 || max_fd > 65536)
	{
		max_fd = 4096;
	}

	for (int fd = 3; fd < static_cast<int>(max_fd); ++fd)
	{
		if (fd != keep_fd)
		{
			close(fd);
		}
	}
}

pid_t WaitPidNoIntr(pid_t pid, int* status, int options)
{
	pid_t result = -1;

	do
	{
		result = waitpid(pid, status, options);
	}
	while (result < 0 && errno == EINTR);

	return result;
}

Result<> SpawnDetachedPosix(StringView program_view, Span<const String> args)
{
	const String program(program_view);
	Array<char*> argv;
	argv.PushBack(const_cast<char*>(program.CStr()));

	for (const String& arg : args)
	{
		argv.PushBack(const_cast<char*>(arg.CStr()));
	}

	argv.PushBack(nullptr);

	int error_pipe[2] = {-1, -1};

	if (pipe(error_pipe) != 0)
	{
		return Error(Format("Can't create process pipe for {}", program_view));
	}

	SetCloseOnExec(error_pipe[0]);
	SetCloseOnExec(error_pipe[1]);

	const pid_t child = fork();

	if (child < 0)
	{
		close(error_pipe[0]);
		close(error_pipe[1]);

		return Error(Format("Can't start {}", program_view));
	}

	if (child == 0)
	{
		close(error_pipe[0]);
		(void)setsid();

		const pid_t grandchild = fork();

		if (grandchild < 0)
		{
			const int err = errno;
			(void)write(error_pipe[1], &err, sizeof(err));
			_exit(127);
		}

		if (grandchild > 0)
		{
			_exit(0);
		}

		CloseInheritedDescriptors(error_pipe[1]);

		if (HasPathSeparator(program.View()))
		{
			execv(program.CStr(), argv.Data());
		}
		else
		{
			execvp(program.CStr(), argv.Data());
		}

		const int err = errno;
		(void)write(error_pipe[1], &err, sizeof(err));
		_exit(127);
	}

	close(error_pipe[1]);
	int child_status = 0;
	(void)WaitPidNoIntr(child, &child_status, 0);

	int exec_errno = 0;
	ssize_t read_bytes = 0;

	do
	{
		read_bytes = read(error_pipe[0], &exec_errno, sizeof(exec_errno));
	}
	while (read_bytes < 0 && errno == EINTR);

	close(error_pipe[0]);

	if (read_bytes > 0 && exec_errno != 0)
	{
		return Error(Format("Can't start {}: {}", program_view, std::strerror(exec_errno)));
	}

	return {};
}
#endif

} // namespace

Result<String> GetExecutablePath()
{
#if CR_PLATFORM_WINDOWS
	Array<wchar_t> buffer;
	buffer.Resize(MAX_PATH);

	for (;;)
	{
		const DWORD length = GetModuleFileNameW(nullptr, buffer.Data(), static_cast<DWORD>(buffer.Size()));

		if (length == 0)
		{
			return Error(Format("Can't find executable path (error {})", static_cast<uint32>(GetLastError())));
		}

		if (length < buffer.Size())
		{
			CR_TRY_ASSIGN(const String utf8, WideToUtf8(Span<const wchar_t>(buffer.Data(), length)));

			return NormalizeSlashes(utf8.View());
		}

		buffer.Resize(buffer.Size() * 2);
	}
#elif CR_PLATFORM_MACOS
	uint32_t size = 0;
	(void)_NSGetExecutablePath(nullptr, &size);

	Array<char> raw;
	raw.Resize(static_cast<size_t>(size) + 1);

	if (_NSGetExecutablePath(raw.Data(), &size) != 0)
	{
		return Error("Can't find executable path");
	}

	char resolved[PATH_MAX];

	if (realpath(raw.Data(), resolved) != nullptr)
	{
		return NormalizeSlashes(StringView(resolved));
	}

	return NormalizeSlashes(StringView(raw.Data()));
#else
	Array<char> buffer;
	buffer.Resize(512);

	for (;;)
	{
		const ssize_t length = readlink("/proc/self/exe", buffer.Data(), buffer.Size());

		if (length < 0)
		{
			return Error(Format("Can't find executable path: {}", std::strerror(errno)));
		}

		if (static_cast<size_t>(length) < buffer.Size())
		{
			return NormalizeSlashes(StringView(buffer.Data(), static_cast<size_t>(length)));
		}

		buffer.Resize(buffer.Size() * 2);
	}
#endif
}

Result<String> GetExecutableFolder()
{
	CR_TRY_ASSIGN(const String path, GetExecutablePath());

	return String(FolderOf(path.View()));
}

Result<> LaunchProcess(StringView path, Span<const String> args)
{
#if CR_PLATFORM_WINDOWS
	const String command_line = BuildWindowsCommandLine(path, args);
	CR_TRY_ASSIGN(Array<wchar_t> wide_command_line, Utf8ToWide(command_line.View()));

	Array<wchar_t> wide_path;
	const wchar_t* application_name = nullptr;

	if (HasPathSeparator(path))
	{
		CR_TRY_ASSIGN(wide_path, Utf8ToWide(path));
		application_name = wide_path.Data();
	}

	STARTUPINFOW startup_info = {};
	startup_info.cb = sizeof(startup_info);
	PROCESS_INFORMATION process_info = {};

	if (!CreateProcessW(
			application_name,
			wide_command_line.Data(),
			nullptr,
			nullptr,
			FALSE,
			CREATE_NEW_PROCESS_GROUP,
			nullptr,
			nullptr,
			&startup_info,
			&process_info))
	{
		return Error(Format("Can't start {} (error {})", path, static_cast<uint32>(GetLastError())));
	}

	CloseHandle(process_info.hThread);
	CloseHandle(process_info.hProcess);

	return {};
#else
	return SpawnDetachedPosix(path, args);
#endif
}

Result<> OpenInFileBrowser(StringView path)
{
	if (path.IsEmpty())
	{
		return Error("Can't open an empty path in the file browser");
	}

#if CR_PLATFORM_WINDOWS
	CR_TRY_ASSIGN(const Array<wchar_t> wide_path, ToWidePath(path));
	const HINSTANCE result = ShellExecuteW(nullptr, L"open", wide_path.Data(), nullptr, nullptr, SW_SHOWNORMAL);

	if (reinterpret_cast<intptr_t>(result) <= 32)
	{
		return Error(Format("Can't open {} in the file browser", path));
	}

	return {};
#elif CR_PLATFORM_MACOS
	const String args[] = {String(path)};

	return SpawnDetachedPosix("open", Span<const String>(args, 1));
#else
	const String args[] = {String(path)};

	return SpawnDetachedPosix("xdg-open", Span<const String>(args, 1));
#endif
}

ChildProcess::~ChildProcess()
{
	Reset();
}

ChildProcess::ChildProcess(ChildProcess&& other) noexcept
	: mpProcessHandle(other.mpProcessHandle),
	  mpJobHandle(other.mpJobHandle),
	  mpReadPipe(other.mpReadPipe),
	  mProcessId(other.mProcessId),
	  mReadFd(other.mReadFd),
	  mReadBuffer(std::move(other.mReadBuffer)),
	  mbEof(other.mbEof),
	  mbKilled(other.mbKilled)
{
	other.mpProcessHandle = nullptr;
	other.mpJobHandle = nullptr;
	other.mpReadPipe = nullptr;
	other.mProcessId = -1;
	other.mReadFd = -1;
	other.mbEof = true;
	other.mbKilled = false;
}

ChildProcess& ChildProcess::operator=(ChildProcess&& other) noexcept
{
	if (this == &other)
	{
		return *this;
	}

	Reset();
	mpProcessHandle = other.mpProcessHandle;
	mpJobHandle = other.mpJobHandle;
	mpReadPipe = other.mpReadPipe;
	mProcessId = other.mProcessId;
	mReadFd = other.mReadFd;
	mReadBuffer = std::move(other.mReadBuffer);
	mbEof = other.mbEof;
	mbKilled = other.mbKilled;

	other.mpProcessHandle = nullptr;
	other.mpJobHandle = nullptr;
	other.mpReadPipe = nullptr;
	other.mProcessId = -1;
	other.mReadFd = -1;
	other.mbEof = true;
	other.mbKilled = false;

	return *this;
}

Result<ChildProcess> ChildProcess::Start(
	StringView program,
	Span<const String> args,
	StringView working_folder,
	EChildProcessOutput output)
{
	if (program.IsEmpty())
	{
		return Error("Can't start a child process with an empty program name");
	}

	const bool capture_output = output == EChildProcessOutput::Capture;

#if CR_PLATFORM_WINDOWS
	const String command_line = BuildWindowsCommandLine(program, args);
	CR_TRY_ASSIGN(Array<wchar_t> wide_command_line, Utf8ToWide(command_line.View()));

	Array<wchar_t> wide_program;
	const wchar_t* application_name = nullptr;

	if (HasPathSeparator(program))
	{
		CR_TRY_ASSIGN(wide_program, Utf8ToWide(program));
		application_name = wide_program.Data();
	}

	Array<wchar_t> wide_working_folder;
	const wchar_t* working_dir_ptr = nullptr;

	if (!working_folder.IsEmpty())
	{
		CR_TRY_ASSIGN(wide_working_folder, ToWidePath(working_folder));
		working_dir_ptr = wide_working_folder.Data();
	}

	HANDLE job_handle = CreateJobObjectW(nullptr, nullptr);

	if (job_handle == nullptr)
	{
		return Error(Format("Can't create job object for {} (error {})", program, static_cast<uint32>(GetLastError())));
	}

	JOBOBJECT_EXTENDED_LIMIT_INFORMATION job_limits = {};
	job_limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;

	if (!SetInformationJobObject(job_handle, JobObjectExtendedLimitInformation, &job_limits, sizeof(job_limits)))
	{
		CloseHandle(job_handle);

		return Error(
			Format("Can't configure job object for {} (error {})", program, static_cast<uint32>(GetLastError())));
	}

	HANDLE read_pipe = nullptr;
	PROCESS_INFORMATION process_info = {};
	BOOL started = FALSE;
	DWORD start_error = 0;

	if (capture_output)
	{
		SECURITY_ATTRIBUTES inherit_attrs = {};
		inherit_attrs.nLength = sizeof(inherit_attrs);
		inherit_attrs.bInheritHandle = TRUE;

		HANDLE write_pipe = nullptr;

		if (!CreatePipe(&read_pipe, &write_pipe, &inherit_attrs, 0))
		{
			const DWORD last_error = GetLastError();
			CloseHandle(job_handle);

			return Error(Format("Can't create output pipe for {} (error {})", program, static_cast<uint32>(last_error)));
		}

		(void)SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

		HANDLE nul_stdin = CreateFileW(
			L"NUL",
			GENERIC_READ,
			FILE_SHARE_READ | FILE_SHARE_WRITE,
			&inherit_attrs,
			OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL,
			nullptr);

		if (nul_stdin == INVALID_HANDLE_VALUE)
		{
			const DWORD last_error = GetLastError();
			CloseHandle(job_handle);
			CloseHandle(read_pipe);
			CloseHandle(write_pipe);

			return Error(Format("Can't open NUL for {} (error {})", program, static_cast<uint32>(last_error)));
		}

		SIZE_T attr_list_size = 0;
		(void)InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_list_size);
		Array<std::byte> attr_list_storage;
		attr_list_storage.Resize(attr_list_size);
		LPPROC_THREAD_ATTRIBUTE_LIST attr_list =
			reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_list_storage.Data());

		if (!InitializeProcThreadAttributeList(attr_list, 1, 0, &attr_list_size))
		{
			CloseHandle(job_handle);
			CloseHandle(nul_stdin);
			CloseHandle(read_pipe);
			CloseHandle(write_pipe);

			return Error(Format("Can't initialize process attributes for {}", program));
		}

		HANDLE inherited_handles[2] = {write_pipe, nul_stdin};

		if (!UpdateProcThreadAttribute(
				attr_list,
				0,
				PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
				inherited_handles,
				sizeof(inherited_handles),
				nullptr,
				nullptr))
		{
			DeleteProcThreadAttributeList(attr_list);
			CloseHandle(job_handle);
			CloseHandle(nul_stdin);
			CloseHandle(read_pipe);
			CloseHandle(write_pipe);

			return Error(Format("Can't restrict inherited handles for {}", program));
		}

		STARTUPINFOEXW startup_info = {};
		startup_info.StartupInfo.cb = sizeof(startup_info);
		startup_info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		startup_info.StartupInfo.hStdInput = nul_stdin;
		startup_info.StartupInfo.hStdOutput = write_pipe;
		startup_info.StartupInfo.hStdError = write_pipe;
		startup_info.lpAttributeList = attr_list;

		const DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW;
		started = CreateProcessW(
			application_name,
			wide_command_line.Data(),
			nullptr,
			nullptr,
			TRUE,
			flags,
			nullptr,
			working_dir_ptr,
			&startup_info.StartupInfo,
			&process_info);

		if (!started)
		{
			start_error = GetLastError();
		}

		DeleteProcThreadAttributeList(attr_list);
		CloseHandle(write_pipe);
		CloseHandle(nul_stdin);
	}
	else
	{
		STARTUPINFOW startup_info = {};
		startup_info.cb = sizeof(startup_info);

		const DWORD flags = CREATE_SUSPENDED | CREATE_NEW_CONSOLE;
		started = CreateProcessW(
			application_name,
			wide_command_line.Data(),
			nullptr,
			nullptr,
			FALSE,
			flags,
			nullptr,
			working_dir_ptr,
			&startup_info,
			&process_info);

		if (!started)
		{
			start_error = GetLastError();
		}
	}

	if (!started)
	{
		CloseHandle(job_handle);

		if (read_pipe != nullptr)
		{
			CloseHandle(read_pipe);
		}

		return Error(Format("Can't start {} (error {})", program, static_cast<uint32>(start_error)));
	}

	if (!AssignProcessToJobObject(job_handle, process_info.hProcess))
	{
		const DWORD last_error = GetLastError();
		TerminateProcess(process_info.hProcess, 1);
		CloseHandle(process_info.hThread);
		CloseHandle(process_info.hProcess);
		CloseHandle(job_handle);

		if (read_pipe != nullptr)
		{
			CloseHandle(read_pipe);
		}

		return Error(
			Format("Can't assign {} to job object (error {})", program, static_cast<uint32>(last_error)));
	}

	(void)ResumeThread(process_info.hThread);
	CloseHandle(process_info.hThread);

	ChildProcess child;
	child.mpProcessHandle = process_info.hProcess;
	child.mpJobHandle = job_handle;
	child.mpReadPipe = read_pipe;
	child.mProcessId = static_cast<int64>(process_info.dwProcessId);
	child.mbEof = !capture_output;

	return child;
#else
	int output_pipe[2] = {-1, -1};

	if (capture_output)
	{
		if (pipe(output_pipe) != 0)
		{
			return Error(Format("Can't create output pipe for {}", program));
		}

		SetCloseOnExec(output_pipe[0]);
		SetCloseOnExec(output_pipe[1]);
	}

	int error_pipe[2] = {-1, -1};

	if (pipe(error_pipe) != 0)
	{
		ClosePosixFd(output_pipe[0]);
		ClosePosixFd(output_pipe[1]);

		return Error(Format("Can't create error pipe for {}", program));
	}

	SetCloseOnExec(error_pipe[0]);
	SetCloseOnExec(error_pipe[1]);

	const String program_string(program);
	const String working_string(working_folder);
	Array<char*> argv;
	argv.PushBack(const_cast<char*>(program_string.CStr()));

	for (const String& arg : args)
	{
		argv.PushBack(const_cast<char*>(arg.CStr()));
	}

	argv.PushBack(nullptr);

	const pid_t pid = fork();

	if (pid < 0)
	{
		ClosePosixFd(output_pipe[0]);
		ClosePosixFd(output_pipe[1]);
		close(error_pipe[0]);
		close(error_pipe[1]);

		return Error(Format("Can't start {}", program));
	}

	if (pid == 0)
	{
		(void)setpgid(0, 0);
		ClosePosixFd(output_pipe[0]);
		close(error_pipe[0]);

		if (capture_output)
		{
			const int dev_null = open("/dev/null", O_RDONLY);

			if (dev_null >= 0)
			{
				(void)dup2(dev_null, STDIN_FILENO);
				close(dev_null);
			}

			(void)dup2(output_pipe[1], STDOUT_FILENO);
			(void)dup2(output_pipe[1], STDERR_FILENO);
			ClosePosixFd(output_pipe[1]);
		}

		CloseInheritedDescriptors(error_pipe[1]);

		if (!working_string.IsEmpty() && chdir(working_string.CStr()) != 0)
		{
			const int err = errno;
			(void)write(error_pipe[1], &err, sizeof(err));
			_exit(127);
		}

		if (HasPathSeparator(program_string.View()))
		{
			execv(program_string.CStr(), argv.Data());
		}
		else
		{
			execvp(program_string.CStr(), argv.Data());
		}

		const int err = errno;
		(void)write(error_pipe[1], &err, sizeof(err));
		_exit(127);
	}

	ClosePosixFd(output_pipe[1]);
	close(error_pipe[1]);

	int exec_errno = 0;
	ssize_t read_bytes = 0;

	do
	{
		read_bytes = read(error_pipe[0], &exec_errno, sizeof(exec_errno));
	}
	while (read_bytes < 0 && errno == EINTR);

	close(error_pipe[0]);

	if (read_bytes > 0 && exec_errno != 0)
	{
		ClosePosixFd(output_pipe[0]);
		int status = 0;
		(void)WaitPidNoIntr(pid, &status, 0);

		return Error(Format("Can't start {}: {}", program, std::strerror(exec_errno)));
	}

	ChildProcess child;
	child.mProcessId = static_cast<int64>(pid);
	child.mReadFd = output_pipe[0];
	child.mbEof = !capture_output;

	return child;
#endif
}

bool ChildProcess::TryPopBufferedLine(String& out_line)
{
	const StringView view = mReadBuffer.View();

	for (size_t index = 0; index < view.Size(); ++index)
	{
		if (view[index] != '\n')
		{
			continue;
		}

		size_t line_end = index;

		if (line_end > 0 && view[line_end - 1] == '\r')
		{
			--line_end;
		}

		out_line = view.Substring(0, line_end);
		mReadBuffer = view.Substring(index + 1);

		return true;
	}

	return false;
}

bool ChildProcess::ReadLine(String& out_line)
{
	if (TryPopBufferedLine(out_line))
	{
		return true;
	}

	if (mbEof)
	{
		return false;
	}

	char chunk[kReadChunkBytes];

	for (;;)
	{
#if CR_PLATFORM_WINDOWS
		if (mpReadPipe == nullptr)
		{
			mbEof = true;

			break;
		}

		DWORD bytes_read = 0;
		const BOOL ok = ReadFile(
			static_cast<HANDLE>(mpReadPipe),
			chunk,
			static_cast<DWORD>(sizeof(chunk)),
			&bytes_read,
			nullptr);

		if (!ok || bytes_read == 0)
		{
			mbEof = true;

			break;
		}

		mReadBuffer.Append(StringView(chunk, static_cast<size_t>(bytes_read)));
#else
		if (mReadFd < 0)
		{
			mbEof = true;

			break;
		}

		ssize_t bytes_read = 0;

		do
		{
			bytes_read = read(mReadFd, chunk, sizeof(chunk));
		}
		while (bytes_read < 0 && errno == EINTR);

		if (bytes_read <= 0)
		{
			mbEof = true;

			break;
		}

		mReadBuffer.Append(StringView(chunk, static_cast<size_t>(bytes_read)));
#endif

		if (TryPopBufferedLine(out_line))
		{
			return true;
		}
	}

	if (!mReadBuffer.IsEmpty())
	{
		StringView remaining = mReadBuffer.View();

		if (remaining.EndsWith("\r"))
		{
			remaining = remaining.Substring(0, remaining.Size() - 1);
		}

		out_line = remaining;
		mReadBuffer.Clear();

		return true;
	}

	return false;
}

Result<int32> ChildProcess::Wait()
{
#if CR_PLATFORM_WINDOWS
	HANDLE process_handle = nullptr;

	{
		UniqueLock lock(mLock);
		CloseWindowsHandle(mpReadPipe);
		process_handle = static_cast<HANDLE>(mpProcessHandle);
	}

	if (process_handle == nullptr)
	{
		return Error("Child process isn't running");
	}

	(void)WaitForSingleObject(process_handle, INFINITE);

	DWORD exit_code = 0;
	const BOOL got_code = GetExitCodeProcess(process_handle, &exit_code);
	const DWORD last_error = got_code ? 0 : GetLastError();

	{
		UniqueLock lock(mLock);
		CloseWindowsHandle(mpProcessHandle);
		CloseWindowsHandle(mpJobHandle);
		mProcessId = -1;
	}

	if (!got_code)
	{
		return Error(Format("Can't read child exit code (error {})", static_cast<uint32>(last_error)));
	}

	return static_cast<int32>(exit_code);
#else
	pid_t pid = -1;

	{
		UniqueLock lock(mLock);
		ClosePosixFd(mReadFd);
		pid = static_cast<pid_t>(mProcessId);
	}

	if (pid <= 0)
	{
		return Error("Child process isn't running");
	}

	int status = 0;
	const pid_t waited = WaitPidNoIntr(pid, &status, 0);

	{
		UniqueLock lock(mLock);
		mProcessId = -1;
	}

	if (waited < 0)
	{
		return Error(Format("Waiting for child process failed: {}", std::strerror(errno)));
	}

	if (WIFEXITED(status))
	{
		return static_cast<int32>(WEXITSTATUS(status));
	}

	if (WIFSIGNALED(status))
	{
		return Error(Format("Child process ended by signal {}", WTERMSIG(status)));
	}

	return Error("Child process ended unexpectedly");
#endif
}

void ChildProcess::Kill()
{
#if CR_PLATFORM_WINDOWS
	UniqueLock lock(mLock);
	mbKilled = true;

	if (mpJobHandle != nullptr)
	{
		(void)TerminateJobObject(static_cast<HANDLE>(mpJobHandle), 1);
	}
	else if (mpProcessHandle != nullptr)
	{
		(void)TerminateProcess(static_cast<HANDLE>(mpProcessHandle), 1);
	}
#else
	pid_t pid = -1;

	{
		UniqueLock lock(mLock);
		mbKilled = true;
		pid = static_cast<pid_t>(mProcessId);
	}

	if (pid <= 0)
	{
		return;
	}

	(void)kill(-pid, SIGTERM);

	for (int attempt = 0; attempt < 20; ++attempt)
	{
		siginfo_t info = {};

		if (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid == pid)
		{
			return;
		}

		if (kill(-pid, 0) != 0 && errno == ESRCH)
		{
			return;
		}

		timespec delay = {0, 10 * 1000 * 1000};
		(void)nanosleep(&delay, nullptr);
	}

	(void)kill(-pid, SIGKILL);
#endif
}

bool ChildProcess::IsRunning() const
{
	UniqueLock lock(mLock);

#if CR_PLATFORM_WINDOWS
	return mpProcessHandle != nullptr;
#else
	return mProcessId > 0;
#endif
}

void ChildProcess::Reset()
{
	if (IsRunning())
	{
		Kill();
		(void)Wait();
	}

	UniqueLock lock(mLock);
#if CR_PLATFORM_WINDOWS
	CloseWindowsHandle(mpReadPipe);
	CloseWindowsHandle(mpProcessHandle);
	CloseWindowsHandle(mpJobHandle);
#else
	ClosePosixFd(mReadFd);
#endif
	mProcessId = -1;
	mReadBuffer.Clear();
	mbEof = false;
	mbKilled = false;
}

} // namespace CR
