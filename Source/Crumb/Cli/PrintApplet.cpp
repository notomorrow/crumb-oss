// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/PrintApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Macros.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/PrintFile.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>

#if CR_PLATFORM_WINDOWS
#	include <cstdio>
#	include <fcntl.h>
#	include <io.h>
#endif

namespace CR::Cli {

namespace {

Arg<String> gArgPrintOut("PrintApplet.Out", "", "The file to write the content to, standard output when empty");

class ScopedBinaryStdout
{
public:
	ScopedBinaryStdout()
	{
#if CR_PLATFORM_WINDOWS
		(void)File::StandardOutput().Flush();
		mPreviousMode = _setmode(_fileno(stdout), _O_BINARY);
#endif
	}

	~ScopedBinaryStdout()
	{
#if CR_PLATFORM_WINDOWS
		(void)File::StandardOutput().Flush();

		if (mPreviousMode != -1)
		{
			(void)_setmode(_fileno(stdout), mPreviousMode);
		}
#endif
	}

private:
#if CR_PLATFORM_WINDOWS
	int mPreviousMode = -1;
#endif
};

} // namespace

Result<void> PrintApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.Size() != 1)
	{
		return CR_MAKE_ERROR("Usage: crumb print <file>[@rev] [-Out <path>]");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	ChunkCache cache;
	ChunkCache* cache_pointer = nullptr;

	if (cache.Open(workspace.GetCacheFolder().View(), workspace.GetConfig().CacheMaxSize).has_value())
	{
		cache_pointer = &cache;
	}

	const String out_path = gArgPrintOut.Get();
	const String temporary_path = out_path.IsEmpty() ? String() : Format("{}.{}.tmp", out_path, UUID().ToString());
	File out_file;
	File* target = &File::StandardOutput();
	Optional<ScopedBinaryStdout> binary_stdout;

	if (!out_path.IsEmpty())
	{
		CR_TRY(out_file.Open(temporary_path.View(), File::EModType::Write, File::EDataType::Binary));
		target = &out_file;
	}
	else
	{
		binary_stdout.Emplace();
	}

	ClientResult<PrintedFile> printed =
		PrintFile(&workspace, connection, words[0].View(), current.View(), cache_pointer, [&](ConstByteView bytes) -> Result<> {
			return target->WriteRaw(bytes.Data(), bytes.Size());
		});

	if (out_path.IsEmpty())
	{
		Result<> flushed = File::StandardOutput().Flush();
		binary_stdout.Unset();

		if (!printed)
		{
			return ToCommandError(printed.error());
		}

		return flushed;
	}

	Result<> closed = out_file.Close();

	if (!printed || !closed)
	{
		(void)RemoveFile(temporary_path.View());

		if (!printed)
		{
			return ToCommandError(printed.error());
		}

		return closed;
	}

	Result<> renamed = RenameFile(temporary_path.View(), out_path.View());

	if (!renamed)
	{
		(void)RemoveFile(temporary_path.View());
	}

	return renamed;
}

CR_DEFINE_APPLET(PrintApplet)

} // namespace CR::Cli
