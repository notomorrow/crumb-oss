// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/IO/WidePath.hpp>

#if defined(_WIN32)

#	include <Core/Format.hpp>
#	include <Core/Utf8.hpp>

#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>

namespace CR {

namespace {

constexpr wchar_t kLongPrefix[] = L"\\\\?\\";
constexpr wchar_t kUncPrefix[] = L"\\\\?\\UNC\\";
constexpr wchar_t kUncStart[] = L"\\\\";

constexpr size_t kMaxShortPathLength = MAX_PATH - 13;

bool StartsWithWide(const Array<wchar_t>& text, const wchar_t* prefix)
{
	for (size_t index = 0; prefix[index] != L'\0'; ++index)
	{
		if (index >= text.Size() || text[index] != prefix[index])
		{
			return false;
		}
	}

	return true;
}

bool IsSlash(wchar_t character)
{
	return character == L'/' || character == L'\\';
}

bool HasDevicePrefix(const Array<wchar_t>& wide)
{
	return wide.Size() > 4 &&
	       IsSlash(wide[0]) &&
	       IsSlash(wide[1]) &&
	       (wide[2] == L'?' || wide[2] == L'.') &&
	       IsSlash(wide[3]);
}

void UseBackslashes(Array<wchar_t>& wide)
{
	for (wchar_t& character : wide)
	{
		if (character == L'/')
		{
			character = L'\\';
		}
	}
}

Result<Array<wchar_t>> MakeFullPath(const Array<wchar_t>& wide, StringView original)
{
	const DWORD full_size = GetFullPathNameW(wide.Data(), 0, nullptr, nullptr);

	if (full_size == 0)
	{
		return Error(Format("Can't make {} an absolute path", original));
	}

	Array<wchar_t> full;
	full.Resize(static_cast<size_t>(full_size));
	const DWORD written = GetFullPathNameW(wide.Data(), full_size, full.Data(), nullptr);

	if (written == 0 || written >= full_size)
	{
		return Error(Format("Can't make {} an absolute path", original));
	}

	full.Resize(static_cast<size_t>(written) + 1);

	return full;
}

Array<wchar_t> AddLongPrefix(const Array<wchar_t>& full)
{
	const bool unc = StartsWithWide(full, kUncStart);
	const wchar_t* prefix = kLongPrefix;
	size_t first = 0;

	if (unc)
	{
		prefix = kUncPrefix;
		first = 2;
	}

	Array<wchar_t> result;

	for (size_t index = 0; prefix[index] != L'\0'; ++index)
	{
		result.PushBack(prefix[index]);
	}

	for (size_t index = first; index < full.Size(); ++index)
	{
		result.PushBack(full[index]);
	}

	return result;
}

} // namespace

Result<Array<wchar_t>> Utf8ToWide(StringView text)
{
	Array<wchar_t> wide;

	if (text.IsEmpty())
	{
		wide.PushBack(L'\0');

		return wide;
	}

	if (HasNullCharacter(text))
	{
		return Error("The text has a null character, which would end it early");
	}

	const int size = MultiByteToWideChar(
		CP_UTF8,
		MB_ERR_INVALID_CHARS,
		text.Data(),
		static_cast<int>(text.Size()),
		nullptr,
		0);

	if (size <= 0)
	{
		return Error(Format("{} is not valid UTF-8", text));
	}

	wide.Resize(static_cast<size_t>(size) + 1);
	MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.Data(), static_cast<int>(text.Size()), wide.Data(), size);
	wide[static_cast<size_t>(size)] = L'\0';

	return wide;
}

Result<String> WideToUtf8(Span<const wchar_t> text)
{
	if (text.IsEmpty())
	{
		return String();
	}

	const int size = WideCharToMultiByte(
		CP_UTF8,
		WC_ERR_INVALID_CHARS,
		text.Data(),
		static_cast<int>(text.Size()),
		nullptr,
		0,
		nullptr,
		nullptr);

	if (size <= 0)
	{
		return Error("The wide text is not valid UTF-16");
	}

	String result;
	result.Resize(static_cast<size_t>(size));
	WideCharToMultiByte(
		CP_UTF8,
		WC_ERR_INVALID_CHARS,
		text.Data(),
		static_cast<int>(text.Size()),
		result.Data(),
		size,
		nullptr,
		nullptr);

	return result;
}

Result<Array<wchar_t>> ToWidePath(StringView path)
{
	CR_TRY_ASSIGN(Array<wchar_t> wide, Utf8ToWide(path));

	if (HasDevicePrefix(wide))
	{
		UseBackslashes(wide);

		return wide;
	}

	CR_TRY_ASSIGN(const Array<wchar_t> full, MakeFullPath(wide, path));

	if (full.Size() - 1 <= kMaxShortPathLength)
	{
		return wide;
	}

	return AddLongPrefix(full);
}

} // namespace CR

#endif
