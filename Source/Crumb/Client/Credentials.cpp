// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Credentials.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Utilities/UUID.hpp>

#include <cstdlib>

#if !CR_PLATFORM_WINDOWS
#	include <cerrno>
#	include <fcntl.h>
#	include <sys/stat.h>
#	include <unistd.h>
#endif

namespace CR {

namespace {

Result<> MakeOwnerOnly(StringView path, bool folder)
{
#if CR_PLATFORM_WINDOWS
	(void)path;
	(void)folder;

	return {};
#else
	const String text(path);

	if (::chmod(text.CStr(), folder ? 0700 : 0600) != 0)
	{
		return CR_MAKE_ERROR("Can't make {} readable by its owner only", path);
	}

	return {};
#endif
}

ConstByteView TextBytes(StringView text)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
}

bool IsValidCredentialField(StringView text)
{
	if (text.IsEmpty() || text[0] == '#')
	{
		return false;
	}

	for (size_t index = 0; index < text.Size(); ++index)
	{
		const uint8 ch = static_cast<uint8>(text[index]);

		if (ch <= 0x20 || ch == 0x7F)
		{
			return false;
		}
	}

	return true;
}

Result<> WritePrivateFileFlushed(StringView path, ConstByteView bytes)
{
#if CR_PLATFORM_WINDOWS
	return WriteFileFlushed(path, bytes);
#else
	const String text(path);
	const int fd = ::open(text.CStr(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);

	if (fd < 0)
	{
		return CR_MAKE_ERROR("Can't create {}", path);
	}

	size_t written_total = 0;
	bool ok = true;

	while (written_total < bytes.Size())
	{
		const ssize_t written = ::write(fd, bytes.Data() + written_total, bytes.Size() - written_total);

		if (written < 0 && errno == EINTR)
		{
			continue;
		}

		if (written <= 0)
		{
			ok = false;
			break;
		}

		written_total += static_cast<size_t>(written);
	}

	ok = ok && ::fsync(fd) == 0;
	(void)::close(fd);

	if (!ok)
	{
		return CR_MAKE_ERROR("Can't write {}", path);
	}

	return {};
#endif
}

} // namespace

Result<String> Credentials::GetDefaultPath()
{
#if CR_PLATFORM_WINDOWS
	char* folder = nullptr;
	size_t length = 0;

	if (_dupenv_s(&folder, &length, String(kCredentialsFolderVariable).CStr()) == 0 && folder != nullptr)
	{
		const String normalized = NormalizeSlashes(StringView(folder));
		std::free(folder);

		if (!normalized.IsEmpty())
		{
			return JoinPath(normalized.View(), kFileName);
		}
	}
#else
	if (const char* folder = std::getenv(String(kCredentialsFolderVariable).CStr()); folder != nullptr && folder[0] != '\0')
	{
		return JoinPath(NormalizeSlashes(StringView(folder)).View(), kFileName);
	}
#endif

	CR_TRY_ASSIGN(const String config, GetUserConfigFolder());

	return Format("{}/Crumb/{}", config, kFileName);
}

Result<Credentials> Credentials::Load(StringView path)
{
	if (!FileExists(path))
	{
		return Credentials();
	}

	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(path));
	Result<Credentials> parsed = Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));

	if (!parsed)
	{
		return CR_MAKE_ERROR("{}: {}", path, parsed.error().Message());
	}

	return parsed;
}

Result<Credentials> Credentials::LoadDefault()
{
	CR_TRY_ASSIGN(const String path, GetDefaultPath());

	return Load(path.View());
}

Result<> Credentials::Save(StringView path) const
{
	for (const ServerCredential& entry : mEntries)
	{
		if (!IsValidCredentialField(entry.Server.View()) || !IsValidCredentialField(entry.Token.View()))
		{
			return CR_MAKE_ERROR("Can't save credentials with whitespace, control characters or a leading '#'");
		}
	}

	const StringView folder = FolderOf(path);

	if (!folder.IsEmpty() && !FolderExists(folder))
	{
		CR_TRY(CreateFolders(folder));
		CR_TRY(MakeOwnerOnly(folder, true));
	}

	const String temporary_path = Format("{}.{}.tmp", path, UUID().ToString());
	const String text = ToText();

	Result<> written = [&]() -> Result<> {
		CR_TRY(WritePrivateFileFlushed(temporary_path.View(), TextBytes(text.View())));

		return RenameFile(temporary_path.View(), path);
	}();

	if (!written)
	{
		(void)RemoveFile(temporary_path.View());
	}

	return written;
}

Optional<String> Credentials::FindToken(StringView server) const
{
	for (const ServerCredential& entry : mEntries)
	{
		if (entry.Server.View() == server)
		{
			return entry.Token;
		}
	}

	return {};
}

void Credentials::SetToken(StringView server, StringView token)
{
	for (ServerCredential& entry : mEntries)
	{
		if (entry.Server.View() == server)
		{
			entry.Token = token;

			return;
		}
	}

	mEntries.PushBack(ServerCredential{String(server), String(token)});
}

bool Credentials::RemoveToken(StringView server)
{
	for (size_t index = 0; index < mEntries.Size(); ++index)
	{
		if (mEntries[index].Server.View() == server)
		{
			mEntries.EraseAt(index);

			return true;
		}
	}

	return false;
}

Result<Credentials> Credentials::Parse(StringView text)
{
	Credentials credentials;
	size_t line_number = 0;

	while (!text.IsEmpty())
	{
		++line_number;
		size_t end = text.Find('\n');
		StringView line = end == kInvalidIndex ? text : text.Substring(0, end);
		text = end == kInvalidIndex ? StringView() : text.Substring(end + 1);
		line = line.Trimmed();

		if (line.IsEmpty() || line[0] == '#')
		{
			continue;
		}

		const size_t space = line.Find(' ');

		if (space == kInvalidIndex)
		{
			return CR_MAKE_ERROR("line {} has a server but no token", line_number);
		}

		const StringView server = line.Substring(0, space);
		const StringView token = line.Substring(space + 1).Trimmed();

		if (token.IsEmpty() || token.Find(' ') != kInvalidIndex)
		{
			return CR_MAKE_ERROR("line {} does not hold one server and one token", line_number);
		}

		credentials.SetToken(server, token);
	}

	return credentials;
}

String Credentials::ToText() const
{
	String text;

	for (const ServerCredential& entry : mEntries)
	{
		text.Append(Format("{} {}\n", entry.Server, entry.Token).View());
	}

	return text;
}

} // namespace CR
