// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/WidePath.hpp>
#include <Shared/ReportSkipped.hpp>

#include <filesystem>
#include <string>

#if defined(_WIN32)

#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>

using namespace CR;

TEST_CASE("Utf8ToWide converts text and refuses bytes that are not UTF-8")
{
	const Result<Array<wchar_t>> good = Utf8ToWide(StringView("a\xC3\xA9"));
	const Result<Array<wchar_t>> empty = Utf8ToWide(StringView());
	const Result<Array<wchar_t>> bad = Utf8ToWide(StringView("a\xC3"));

	REQUIRE(good.has_value());
	REQUIRE(good->Size() == 3);
	CHECK((*good)[1] == 0xE9);
	CHECK((*good)[2] == L'\0');
	REQUIRE(empty.has_value());
	CHECK(empty->Size() == 1);
	CHECK_FALSE(bad.has_value());
}

TEST_CASE("ToWidePath leaves a short path alone and prefixes a long one")
{
	String long_path("C:/Folder");

	for (int32 level = 0; level < 6; ++level)
	{
		long_path.Append(StringView("/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));
	}

	const Result<Array<wchar_t>> short_path = ToWidePath(StringView("C:/Folder/File.bin"));
	const Result<Array<wchar_t>> prefixed = ToWidePath(long_path.View());
	const Result<Array<wchar_t>> already = ToWidePath(StringView("\\\\?\\C:\\Folder\\File.bin"));
	const Result<Array<wchar_t>> bad = ToWidePath(StringView("C:/\xC3"));

	REQUIRE(short_path.has_value());
	CHECK(std::wstring(short_path->Data()) == L"C:/Folder/File.bin");
	REQUIRE(prefixed.has_value());
	CHECK(std::wstring(prefixed->Data()).starts_with(L"\\\\?\\C:\\Folder\\bbbb"));
	REQUIRE(already.has_value());
	CHECK(std::wstring(already->Data()) == L"\\\\?\\C:\\Folder\\File.bin");
	CHECK_FALSE(bad.has_value());
}

TEST_CASE("ToWidePath leaves device paths as they are and doesn't take them for network paths")
{
	String long_tail;

	for (int32 level = 0; level < 6; ++level)
	{
		long_tail.Append(StringView("/cccccccccccccccccccccccccccccccccccccccccccccccccc"));
	}

	const String slashed_long = Format("//?/C:/Folder{}", long_tail);
	const Result<Array<wchar_t>> slashed = ToWidePath(slashed_long.View());
	const Result<Array<wchar_t>> device = ToWidePath(StringView("\\\\.\\C:\\Folder\\File.bin"));
	const Result<Array<wchar_t>> slashed_device = ToWidePath(StringView("//./C:/Folder/File.bin"));

	REQUIRE(slashed.has_value());
	CHECK(std::wstring(slashed->Data()).starts_with(L"\\\\?\\C:\\Folder\\cccc"));
	CHECK_FALSE(std::wstring(slashed->Data()).starts_with(L"\\\\?\\UNC"));
	REQUIRE(device.has_value());
	CHECK(std::wstring(device->Data()) == L"\\\\.\\C:\\Folder\\File.bin");
	REQUIRE(slashed_device.has_value());
	CHECK(std::wstring(slashed_device->Data()) == L"\\\\.\\C:\\Folder\\File.bin");
}

TEST_CASE("ToWidePath prefixes a long network path with UNC")
{
	String long_unc("//server/share");

	for (int32 level = 0; level < 6; ++level)
	{
		long_unc.Append(StringView("/dddddddddddddddddddddddddddddddddddddddddddddddddd"));
	}

	const Result<Array<wchar_t>> wide = ToWidePath(long_unc.View());

	REQUIRE(wide.has_value());
	CHECK(std::wstring(wide->Data()).starts_with(L"\\\\?\\UNC\\server\\share\\dddd"));
}

TEST_CASE("Utf8ToWide refuses a null character")
{
	CHECK_FALSE(Utf8ToWide(StringView("a\0b", 3)).has_value());
}

TEST_CASE("ToWidePath measures the full path, so a short name in a deep folder gets the prefix")
{
	const std::wstring first_level = std::filesystem::temp_directory_path().wstring() + L"cr_wide_deep";
	std::wstring deep = first_level;

	while (deep.size() + 42 < 250)
	{
		deep += L"\\eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee";
	}

	std::error_code error;
	std::filesystem::create_directories(std::filesystem::path(deep), error);
	REQUIRE_FALSE(error);

	std::wstring previous(MAX_PATH * 4, L'\0');
	previous.resize(GetCurrentDirectoryW(static_cast<DWORD>(previous.size()), previous.data()));

	if (SetCurrentDirectoryW(deep.c_str()) == 0)
	{
		ReportSkipped("The deep folder could not be made the current folder, so this check was skipped");
	}
	else
	{
		const String name("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff.bin");
		const Result<Array<wchar_t>> wide = ToWidePath(name.View());
		(void)SetCurrentDirectoryW(previous.c_str());

		REQUIRE(wide.has_value());
		CHECK(std::wstring(wide->Data()).starts_with(L"\\\\?\\"));
		CHECK(std::wstring(wide->Data()).ends_with(L"\\" + std::wstring(name.CStr(), name.CStr() + name.Size())));
	}

	std::filesystem::remove_all(std::filesystem::path(L"\\\\?\\" + first_level), error);
}

TEST_CASE("ToWidePath prefixes a full path from 248 characters, where folder creation starts failing")
{
	String folder("C:/Folder/");

	while (folder.Size() < 247)
	{
		folder.Append(StringView("g"));
	}

	const String at_247 = folder;
	folder.Append(StringView("g"));
	const String at_248 = folder;

	while (folder.Size() < 259)
	{
		folder.Append(StringView("g"));
	}

	const Result<Array<wchar_t>> short_path = ToWidePath(at_247.View());
	const Result<Array<wchar_t>> first_long = ToWidePath(at_248.View());
	const Result<Array<wchar_t>> last_short_window = ToWidePath(folder.View());

	REQUIRE(short_path.has_value());
	CHECK_FALSE(std::wstring(short_path->Data()).starts_with(L"\\\\?\\"));
	REQUIRE(first_long.has_value());
	CHECK(std::wstring(first_long->Data()).starts_with(L"\\\\?\\C:\\Folder\\gggg"));
	REQUIRE(last_short_window.has_value());
	CHECK(std::wstring(last_short_window->Data()).starts_with(L"\\\\?\\C:\\Folder\\gggg"));
}

TEST_CASE("ToWidePath gives a long path prefix followed by forward slashes its backslashes")
{
	const Result<Array<wchar_t>> mixed = ToWidePath(StringView("\\\\?\\C:/Folder/File.bin"));
	const Result<Array<wchar_t>> mixed_device = ToWidePath(StringView("\\\\./C:/Folder/File.bin"));

	REQUIRE(mixed.has_value());
	CHECK(std::wstring(mixed->Data()) == L"\\\\?\\C:\\Folder\\File.bin");
	REQUIRE(mixed_device.has_value());
	CHECK(std::wstring(mixed_device->Data()) == L"\\\\.\\C:\\Folder\\File.bin");
}

TEST_CASE("ToWidePath prefixes a short relative name whose full path falls between 248 and 259 characters")
{
	const std::wstring first_level = std::filesystem::temp_directory_path().wstring() + L"cr_wide_window";
	std::wstring deep = first_level;

	while (deep.size() + 21 < 200)
	{
		deep += L"\\hhhhhhhhhhhhhhhhhhhh";
	}

	std::error_code error;
	std::filesystem::create_directories(std::filesystem::path(deep), error);
	REQUIRE_FALSE(error);

	String name;

	while (deep.size() + 1 + name.Size() < 252)
	{
		name.Append(StringView("i"));
	}

	std::wstring previous(MAX_PATH * 4, L'\0');
	previous.resize(GetCurrentDirectoryW(static_cast<DWORD>(previous.size()), previous.data()));
	REQUIRE(SetCurrentDirectoryW(deep.c_str()) != 0);

	const Result<Array<wchar_t>> wide = ToWidePath(name.View());
	(void)SetCurrentDirectoryW(previous.c_str());

	REQUIRE(wide.has_value());
	CHECK(std::wstring(wide->Data()).starts_with(L"\\\\?\\"));
	CHECK(std::wstring(wide->Data()).ends_with(L"\\" + std::wstring(name.CStr(), name.CStr() + name.Size())));

	std::filesystem::remove_all(std::filesystem::path(L"\\\\?\\" + first_level), error);
}

TEST_CASE("WideToUtf8 converts wide text and refuses an unpaired surrogate")
{
	const wchar_t good[] = {L'a', static_cast<wchar_t>(0xE9)};
	const wchar_t bad[] = {L'a', static_cast<wchar_t>(0xD800)};

	const Result<String> converted = WideToUtf8(Span<const wchar_t>(good, 2));
	const Result<String> empty = WideToUtf8(Span<const wchar_t>());

	REQUIRE(converted.has_value());
	CHECK(*converted == StringView("a\xC3\xA9"));
	REQUIRE(empty.has_value());
	CHECK(empty->IsEmpty());
	CHECK_FALSE(WideToUtf8(Span<const wchar_t>(bad, 2)).has_value());
}

#endif
