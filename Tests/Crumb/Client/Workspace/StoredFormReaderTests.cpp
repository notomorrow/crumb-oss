// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

using namespace CR;

namespace {



String MakeCrLfText(size_t size)
{
	String text;
	size_t line = 0;

	while (text.Size() < size)
	{
		const size_t window_end = (text.Size() / StoredFormReader::kWindowSize + 1) * StoredFormReader::kWindowSize;

		if (window_end - text.Size() < 64)
		{
			while (text.Size() < window_end - 1)
			{
				text.Append("x");
			}

			text.Append("\r\n");
		}

		text.Append(Format("Line {} of the text, with a lone \r in it\r\n", line).View());
		++line;
	}

	text.Append("Last line with a final CR\r");

	return text;
}


String ReadAllStored(StringView path, const FileType& type)
{
	StoredFormReader reader;
	String stored;

	if (!reader.Open(path, type))
	{
		return "<error>";
	}

	for (;;)
	{
		Result<ConstByteView> bytes = reader.Read();

		if (!bytes)
		{
			return "<error>";
		}

		if (bytes->IsEmpty())
		{
			return stored;
		}

		stored.Append(StringView(reinterpret_cast<const char*>(bytes->Data()), bytes->Size()));
	}
}

} // namespace

TEST_CASE("StoredFormReader: a CRLF Text file hashes and chunks the same as its LF twin")
{
	const TempPath folder("StoredFormText", true);
	const String crlf = MakeCrLfText(3 * StoredFormReader::kWindowSize + 12345);
	const String lf = NormalizeLineEndings(crlf.View());
	REQUIRE(crlf.Size() > lf.Size());

	const String crlf_path = folder.Sub("Crlf.txt");
	const String lf_path = folder.Sub("Lf.txt");
	REQUIRE(WriteTestFile(crlf_path.View(), crlf.View()));
	REQUIRE(WriteTestFile(lf_path.View(), lf.View()));

	const FileType text = FileType::Default(EFileTypeBase::Text);
	CHECK(ReadAllStored(crlf_path.View(), text) == lf);
	CHECK(ReadAllStored(lf_path.View(), text) == lf);

	Result<StoredFormHash> crlf_hash = HashStoredForm(crlf_path.View(), text);
	Result<StoredFormHash> lf_hash = HashStoredForm(lf_path.View(), text);
	REQUIRE(crlf_hash.has_value());
	REQUIRE(lf_hash.has_value());
	CHECK(crlf_hash->Id == HashContent(TextBytes(lf.View())));
	CHECK(crlf_hash->Id == lf_hash->Id);
	CHECK(crlf_hash->Size == lf.Size());
	CHECK(crlf_hash->FileSize == crlf.Size());

	Result<ChunkedContent> expected = ChunkBytes(TextBytes(lf.View()));
	REQUIRE(expected.has_value());
	CHECK(expected->Chunks.Size() > 1);

	size_t delivered = 0;
	bool delivered_match = true;
	Result<ChunkedContent> chunked = ChunkStoredForm(
		crlf_path.View(),
		text,
		{},
		nullptr,
		[&](const ContentChunk& chunk, ConstByteView bytes) -> Result<> {
			delivered_match = delivered_match && HashContent(bytes) == chunk.Hash;
			++delivered;

			return {};
		});
	REQUIRE(chunked.has_value());
	CHECK(chunked->Id == expected->Id);
	CHECK(chunked->Size == lf.Size());
	CHECK(chunked->Chunks.Size() == expected->Chunks.Size());
	CHECK(delivered == expected->Chunks.Size());
	CHECK(delivered_match);

	for (size_t index = 0; index < chunked->Chunks.Size() && index < expected->Chunks.Size(); ++index)
	{
		CHECK(chunked->Chunks[index] == expected->Chunks[index]);
	}

	const String tiny_path = folder.Sub("Tiny.txt");
	REQUIRE(WriteTestFile(tiny_path.View(), "\r"));
	CHECK(ReadAllStored(tiny_path.View(), text) == "\r");
	const String empty_path = folder.Sub("Empty.txt");
	REQUIRE(WriteTestFile(empty_path.View(), ""));
	CHECK(HashStoredForm(empty_path.View(), text)->Id == HashContent({}));
}

TEST_CASE("StoredFormReader: a Binary file with CR LF bytes is read untouched")
{
	const TempPath folder("StoredFormBinary", true);
	const String bytes = MakeCrLfText(StoredFormReader::kWindowSize + 999);
	const String path = folder.Sub("Data.bin");
	REQUIRE(WriteTestFile(path.View(), bytes.View()));

	const FileType binary = FileType::Default(EFileTypeBase::Binary);
	CHECK(ReadAllStored(path.View(), binary) == bytes);

	Result<StoredFormHash> hash = HashStoredForm(path.View(), binary);
	REQUIRE(hash.has_value());
	CHECK(hash->Id == HashContent(TextBytes(bytes.View())));
	CHECK(hash->Id != HashContent(TextBytes(NormalizeLineEndings(bytes.View()).View())));
	CHECK(hash->Size == bytes.Size());

	Result<ChunkedContent> chunked = ChunkStoredForm(path.View(), binary);
	REQUIRE(chunked.has_value());
	CHECK(chunked->Id == hash->Id);
	CHECK(chunked->Size == bytes.Size());

	CHECK_FALSE(HashStoredForm(folder.Sub("Missing.bin").View(), binary).has_value());
}
