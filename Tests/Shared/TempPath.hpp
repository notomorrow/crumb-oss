// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>

#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>

namespace CR {

class TempPath
{
public:
	explicit TempPath(const char* name, bool folder = false)
	{
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		mPath = std::filesystem::temp_directory_path() /
		        (std::string("cr_tests_") + name + "_" + std::to_string(stamp));
		mText = mPath.generic_string();
		std::filesystem::remove_all(mPath);

		if (folder)
		{
			std::filesystem::create_directories(mPath);
		}
	}

	~TempPath()
	{
		std::error_code error;
		std::filesystem::remove_all(mPath, error);
	}

	TempPath(const TempPath&) = delete;
	TempPath& operator=(const TempPath&) = delete;

	String Path() const
	{
		return View();
	}

	StringView View() const
	{
		return StringView(mText.data(), mText.size());
	}

	String Sub(const char* name) const
	{
		return Format("{}/{}", Path(), name);
	}

private:
	std::filesystem::path mPath;
	std::string mText;
};

} // namespace CR
