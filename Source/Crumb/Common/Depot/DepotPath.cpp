// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/DepotPath.hpp>

#include <Core/Characters.hpp>
#include <Core/Utf8.hpp>

#include <array>

namespace CR {

namespace {

constexpr StringView kRefusedCharacters = "<>:\"|?*/\\@#";

constexpr std::array<bool, 128> MakeRefusedAsciiTable()
{
	std::array<bool, 128> table{};

	for (size_t index = 0; index < kRefusedCharacters.Size(); ++index)
	{
		table[static_cast<uint8>(kRefusedCharacters[index])] = true;
	}

	return table;
}

constexpr std::array<bool, 128> kRefusedAscii = MakeRefusedAsciiTable();

constexpr StringView kDeviceNames[] = {
	"CON",
	"PRN",
	"AUX",
	"NUL",
	"CONIN$",
	"CONOUT$",
	"COM0",
	"COM1",
	"COM2",
	"COM3",
	"COM4",
	"COM5",
	"COM6",
	"COM7",
	"COM8",
	"COM9",
	"COM\xC2\xB9",
	"COM\xC2\xB2",
	"COM\xC2\xB3",
	"LPT0",
	"LPT1",
	"LPT2",
	"LPT3",
	"LPT4",
	"LPT5",
	"LPT6",
	"LPT7",
	"LPT8",
	"LPT9",
	"LPT\xC2\xB9",
	"LPT\xC2\xB2",
	"LPT\xC2\xB3",
};

bool IsControlCodePoint(uint32 code_point)
{
	return code_point < 0x20 || (code_point >= 0x7F && code_point <= 0x9F);
}

bool IsDeviceName(StringView segment)
{
	const size_t dot = segment.Find('.');
	const StringView stem = (dot == kInvalidIndex ? segment : segment.Substring(0, dot)).Trimmed();

	if (stem.Size() < 3 || stem.Size() > 7)
	{
		return false;
	}

	const char first = ToLowerAscii(stem[0]);

	if (first != 'c' && first != 'p' && first != 'a' && first != 'n' && first != 'l')
	{
		return false;
	}

	for (const StringView name : kDeviceNames)
	{
		if (EqualsIgnoreAsciiCase(stem, name))
		{
			return true;
		}
	}

	return false;
}

bool IsPairUpper(uint32 code, uint32 first, uint32 last)
{
	return code >= first && code <= last && ((code - first) % 2) == 0;
}

uint32 FoldGreekSymbol(uint32 code)
{
	if (IsPairUpper(code, 0x3D8, 0x3EF))
	{
		return code + 1;
	}

	switch (code)
	{
	case 0x3CF:
		return 0x3D7;
	case 0x3D0:
		return 0x3B2;
	case 0x3D1:
		return 0x3B8;
	case 0x3D5:
		return 0x3C6;
	case 0x3D6:
		return 0x3C0;
	case 0x3F0:
		return 0x3BA;
	case 0x3F1:
		return 0x3C1;
	case 0x3F4:
		return 0x3B8;
	case 0x3F5:
		return 0x3B5;
	case 0x3F7:
		return 0x3F8;
	case 0x3F9:
		return 0x3F2;
	case 0x3FA:
		return 0x3FB;
	case 0x3FD:
	case 0x3FE:
	case 0x3FF:
		return code - 130;
	default:
		return code;
	}
}

uint32 FoldCodePoint(uint32 code)
{
	if (code < 0x80)
	{
		return (code >= 'A' && code <= 'Z') ? code + 0x20 : code;
	}

	if (code == 0xB5)
	{
		return 0x3BC;
	}

	if (code >= 0xC0 && code <= 0xDE && code != 0xD7)
	{
		return code + 0x20;
	}

	if (IsPairUpper(code, 0x100, 0x12F) || IsPairUpper(code, 0x132, 0x137) || IsPairUpper(code, 0x139, 0x148) || IsPairUpper(code, 0x14A, 0x177) || IsPairUpper(code, 0x179, 0x17E))
	{
		return code + 1;
	}

	if (code == 0x178)
	{
		return 0xFF;
	}

	if (code == 0x17F)
	{
		return 's';
	}

	if (code == 0x370 || code == 0x372 || code == 0x376)
	{
		return code + 1;
	}

	if (code == 0x37F)
	{
		return 0x3F3;
	}

	if (code == 0x386)
	{
		return 0x3AC;
	}

	if (code >= 0x388 && code <= 0x38A)
	{
		return code + 37;
	}

	if (code == 0x38C)
	{
		return 0x3CC;
	}

	if (code == 0x38E || code == 0x38F)
	{
		return code + 63;
	}

	if ((code >= 0x391 && code <= 0x3A1) || (code >= 0x3A3 && code <= 0x3AB))
	{
		return code + 0x20;
	}

	if (code == 0x3C2)
	{
		return 0x3C3;
	}

	if (code >= 0x3CF && code <= 0x3FF)
	{
		return FoldGreekSymbol(code);
	}

	if (code >= 0x400 && code <= 0x40F)
	{
		return code + 0x50;
	}

	if (code >= 0x410 && code <= 0x42F)
	{
		return code + 0x20;
	}

	if (code == 0x4C0)
	{
		return 0x4CF;
	}

	if (IsPairUpper(code, 0x460, 0x481) || IsPairUpper(code, 0x48A, 0x4BF) || IsPairUpper(code, 0x4D0, 0x52F))
	{
		return code + 1;
	}

	if (IsPairUpper(code, 0x4C1, 0x4CE))
	{
		return code + 1;
	}

	return code;
}

Result<> CheckSegment(StringView segment)
{
	if (segment.IsEmpty())
	{
		return CR_MAKE_ERROR("it has an empty segment");
	}

	if (segment == "." || segment == "..")
	{
		return CR_MAKE_ERROR("it has a '{}' segment", segment);
	}

	if (segment.Size() > kMaxPathSegmentSize)
	{
		return CR_MAKE_ERROR("a segment is {} bytes, more than the {} allowed", segment.Size(), kMaxPathSegmentSize);
	}

	const char* data = segment.Data();
	const size_t size = segment.Size();
	size_t index = 0;

	while (index < size)
	{
		const uint8 byte = static_cast<uint8>(data[index]);

		if (byte < 0x80)
		{
			if (byte < 0x20 || byte == 0x7F)
			{
				if (!IsValidUtf8(segment.Substring(index)))
				{
					return CR_MAKE_ERROR("it isn't valid UTF-8");
				}

				return CR_MAKE_ERROR("it has the control character U+{:04X}", static_cast<uint32>(byte));
			}

			if (kRefusedAscii[byte])
			{
				if (!IsValidUtf8(segment.Substring(index)))
				{
					return CR_MAKE_ERROR("it isn't valid UTF-8");
				}

				return CR_MAKE_ERROR("it has the character '{}', which paths can't hold", static_cast<char>(byte));
			}

			++index;
			continue;
		}

		uint32 code_point = 0;

		if (!ReadUtf8CodePoint(segment, index, code_point))
		{
			return CR_MAKE_ERROR("it isn't valid UTF-8");
		}

		if (IsControlCodePoint(code_point))
		{
			if (!IsValidUtf8(segment.Substring(index)))
			{
				return CR_MAKE_ERROR("it isn't valid UTF-8");
			}

			return CR_MAKE_ERROR("it has the control character U+{:04X}", code_point);
		}
	}

	const char last = segment[segment.Size() - 1];

	if (last == '.' || last == ' ')
	{
		return CR_MAKE_ERROR("the segment '{}' ends in a {}", segment, last == '.' ? "dot" : "space");
	}

	if (IsDeviceName(segment))
	{
		return CR_MAKE_ERROR("'{}' is a name Windows keeps for a device", segment);
	}

	return {};
}

Result<> ValidateSegments(StringView path, size_t& out_count)
{
	out_count = 0;
	size_t start = 0;

	for (;;)
	{
		const size_t slash = path.Find('/', start);
		const StringView segment = path.Substring(start, slash == kInvalidIndex ? kInvalidIndex : slash - start);
		CR_TRY(CheckSegment(segment));
		++out_count;

		if (slash == kInvalidIndex)
		{
			return {};
		}

		start = slash + 1;
	}
}

size_t SkipSlashes(StringView text, size_t start, size_t count)
{
	size_t position = start;

	for (size_t index = 0; index < count; ++index)
	{
		const size_t slash = text.Find('/', position);

		if (slash == kInvalidIndex)
		{
			return kInvalidIndex;
		}

		position = slash + 1;
	}

	return position;
}

} // namespace

Result<> ValidatePathSegment(StringView segment)
{
	Result<> valid = CheckSegment(segment);

	if (!valid)
	{
		return CR_MAKE_ERROR("The path segment '{}' is refused: {}", segment, valid.error().Message());
	}

	return {};
}

Result<> ValidateStreamPath(StringView path)
{
	if (path.Size() > kMaxDepotPathSize)
	{
		return CR_MAKE_ERROR("The path is {} bytes, more than the {} allowed", path.Size(), kMaxDepotPathSize);
	}

	size_t count = 0;
	Result<> valid = ValidateSegments(path, count);

	if (!valid)
	{
		return CR_MAKE_ERROR("The path '{}' is refused: {}", path, valid.error().Message());
	}

	return {};
}

String FoldPathCase(StringView path)
{
	const size_t size = path.Size();
	String folded;

	if (size == 0)
	{
		return folded;
	}

	const char* src = path.Data();
	char* dst = folded.AppendUninitialized(size);
	size_t index = 0;

	while (index < size)
	{
		const uint8 byte = static_cast<uint8>(src[index]);

		if (byte >= 0x80)
		{
			break;
		}

		dst[index] = (byte >= 'A' && byte <= 'Z') ? static_cast<char>(byte + 0x20) : static_cast<char>(byte);
		++index;
	}

	if (index == size)
	{
		return folded;
	}

	folded.Truncate(index);

	while (index < size)
	{
		const uint8 byte = static_cast<uint8>(src[index]);

		if (byte < 0x80)
		{
			folded.Append(ToLowerAscii(src[index]));
			++index;
			continue;
		}

		const size_t start = index;
		uint32 code_point = 0;

		if (!ReadUtf8CodePoint(path, index, code_point))
		{
			folded.Append(src[index]);
			++index;
			continue;
		}

		const uint32 folded_point = FoldCodePoint(code_point);

		if (folded_point == code_point)
		{
			folded.Append(path.Substring(start, index - start));
		}
		else
		{
			AppendUtf8CodePoint(folded_point, folded);
		}
	}

	return folded;
}

Result<DepotPath> DepotPath::Parse(StringView text)
{
	if (text.Size() > kMaxDepotPathSize)
	{
		return CR_MAKE_ERROR("A depot path is {} bytes, more than the {} allowed", text.Size(), kMaxDepotPathSize);
	}

	if (!text.StartsWith("//"))
	{
		return CR_MAKE_ERROR("The depot path '{}' doesn't start with //", text);
	}

	size_t count = 0;
	Result<> valid = ValidateSegments(text.Substring(2), count);

	if (!valid)
	{
		return CR_MAKE_ERROR("The depot path '{}' is refused: {}", text, valid.error().Message());
	}

	if (count < 3)
	{
		return CR_MAKE_ERROR("The depot path '{}' needs a depot, a stream and a file, as in //Depot/Stream/File", text);
	}

	DepotPath path;
	path.mText = text;
	path.mFolded = FoldPathCase(text);
	path.mStreamStart = static_cast<uint32>(SkipSlashes(text, 2, 1));
	path.mPathStart = static_cast<uint32>(SkipSlashes(text, 2, 2));
	path.mFoldedPathStart = static_cast<uint32>(SkipSlashes(path.mFolded.View(), 2, 2));

	return path;
}

Result<DepotPath> DepotPath::FromParts(StringView stream_root, StringView stream_path)
{
	if (!stream_root.StartsWith("//"))
	{
		return CR_MAKE_ERROR("The stream root '{}' doesn't start with //", stream_root);
	}

	size_t root_segments = 0;
	Result<> root_valid = ValidateSegments(stream_root.Substring(2), root_segments);

	if (!root_valid)
	{
		return CR_MAKE_ERROR("The stream root '{}' is refused: {}", stream_root, root_valid.error().Message());
	}

	if (root_segments != 2)
	{
		return CR_MAKE_ERROR("The stream root '{}' must name a depot and a stream, as in //Depot/Stream", stream_root);
	}

	Result<> path_valid = ValidateStreamPath(stream_path);

	if (!path_valid)
	{
		return CR_MAKE_ERROR("The stream path '{}' is refused: {}", stream_path, path_valid.error().Message());
	}

	const size_t total_size = stream_root.Size() + 1 + stream_path.Size();

	if (total_size > kMaxDepotPathSize)
	{
		return CR_MAKE_ERROR(
			"A depot path is {} bytes, more than the {} allowed",
			total_size,
			kMaxDepotPathSize);
	}

	DepotPath path;
	path.mText.Reserve(total_size);
	path.mText.Append(stream_root);
	path.mText.Append('/');
	path.mText.Append(stream_path);
	path.mFolded = FoldPathCase(path.mText.View());
	path.mStreamStart = static_cast<uint32>(SkipSlashes(path.mText.View(), 2, 1));
	path.mPathStart = static_cast<uint32>(stream_root.Size() + 1);
	path.mFoldedPathStart = static_cast<uint32>(SkipSlashes(path.mFolded.View(), 2, 2));

	return path;
}

StringView DepotPath::Depot() const
{
	return IsEmpty() ? StringView() : mText.View().Substring(2, mStreamStart - 3);
}

StringView DepotPath::Stream() const
{
	return IsEmpty() ? StringView() : mText.View().Substring(mStreamStart, mPathStart - mStreamStart - 1);
}

StringView DepotPath::StreamRoot() const
{
	return IsEmpty() ? StringView() : mText.View().Substring(0, mPathStart - 1);
}

StringView DepotPath::StreamPath() const
{
	return mText.View().Substring(mPathStart);
}

StringView DepotPath::FileName() const
{
	const size_t slash = mText.View().FindLast('/');

	return slash == kInvalidIndex ? StringView() : mText.View().Substring(slash + 1);
}

StringView DepotPath::FoldedStreamPath() const
{
	return mFolded.View().Substring(mFoldedPathStart);
}

} // namespace CR
