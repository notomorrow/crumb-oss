// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Bits.hpp>
#include <Crumb/Client/Workspace/DetectFileType.hpp>
#include <Crumb/Common/Text/TextContent.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

using namespace CR;

namespace {


EFileTypeBase DetectText(const TempPath& folder, StringView text)
{
	const String path = folder.Sub("File");
	const bool written = WriteTestFile(path.View(), text);
	CHECK(written);
	Result<EFileTypeBase> base = DetectFileTypeBase(path.View());
	CHECK(base.has_value());

	return base ? *base : EFileTypeBase::Binary;
}


String MakePadded(size_t size, size_t offset, StringView text)
{
	String padded;

	while (padded.Size() < offset)
	{
		padded.Append("a");
	}

	padded.Append(text);

	while (padded.Size() < size)
	{
		padded.Append("b");
	}

	return padded;
}

} // namespace

TEST_CASE("DetectFileTypeBase: reads the whole file as IsTextContent would, across window ends")
{
	const TempPath folder("DetectFileType", true);

	CHECK(DetectText(folder, "") == EFileTypeBase::Text);
	CHECK(DetectText(folder, "plain\r\ntext\n") == EFileTypeBase::Text);
	CHECK(DetectText(folder, "Caf\xC3\xA9 \xF0\x9F\x8D\x9E") == EFileTypeBase::Text);
	CHECK(DetectText(folder, StringView("nul\0here", 8)) == EFileTypeBase::Binary);
	CHECK(DetectText(folder, "cut \xC3") == EFileTypeBase::Binary);
	CHECK(DetectText(folder, "bad \xFF byte") == EFileTypeBase::Binary);

	const size_t first_read = 1 * kMiB + 3;

	for (size_t back = 1; back <= 3; ++back)
	{
		CAPTURE(back);
		const String straddling = MakePadded(2 * kMiB, first_read - back, "\xF0\x9F\x8D\x9E");
		CHECK(DetectText(folder, straddling.View()) == EFileTypeBase::Text);
		CHECK(IsTextContent(TextBytes(straddling.View())));
	}

	const String late_nul = MakePadded(kTextNullScanSize + 100, kTextNullScanSize + 10, StringView("\0", 1));
	CHECK(DetectText(folder, late_nul.View()) == EFileTypeBase::Text);
	CHECK(IsTextContent(TextBytes(late_nul.View())));

	const String early_nul = MakePadded(kTextNullScanSize + 100, kTextNullScanSize - 1, StringView("\0", 1));
	CHECK(DetectText(folder, early_nul.View()) == EFileTypeBase::Binary);

	const String late_bad = MakePadded(3 * kMiB, 2 * kMiB + 17, "\xC0\x80");
	CHECK(DetectText(folder, late_bad.View()) == EFileTypeBase::Binary);
	CHECK_FALSE(IsTextContent(TextBytes(late_bad.View())));

	CHECK_FALSE(DetectFileTypeBase(folder.Sub("Missing").View()).has_value());
}
