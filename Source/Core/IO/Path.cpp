// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/IO/Path.hpp>

#include <Core/Characters.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/TextParsing.hpp>
#include <Core/Utf8.hpp>
#include <Core/StringUtil.hpp>

namespace CR {

namespace {

constexpr StringView kReservedFileNames[] = {
	"CON",
	"PRN",
	"AUX",
	"NUL",
	"COM1",
	"COM2",
	"COM3",
	"COM4",
	"COM5",
	"COM6",
	"COM7",
	"COM8",
	"COM9",
	"LPT1",
	"LPT2",
	"LPT3",
	"LPT4",
	"LPT5",
	"LPT6",
	"LPT7",
	"LPT8",
	"LPT9"};

bool IsReservedFileName(StringView name)
{
	for (const StringView reserved : kReservedFileNames)
	{
		if (EqualsIgnoreAsciiCase(name, reserved))
		{
			return true;
		}
	}

	return false;
}

size_t FileNameStart(StringView path)
{
	for (size_t index = path.Size(); index > 0; --index)
	{
		if (path[index - 1] == '/')
		{
			return index;
		}
	}

	return 0;
}

size_t FindSegmentEnd(StringView text, size_t start)
{
	size_t end = start;

	while (end < text.Size() && text[end] != '/')
	{
		++end;
	}

	return end;
}

struct PathRoot
{
	String Text;
	size_t Length = 0;

	bool bFixed = false;
};

bool IsRealName(StringView name)
{
	return !name.IsEmpty() && name != StringView(".") && name != StringView("..");
}

bool ReadNetworkRoot(StringView text, PathRoot& out_root)
{
	if (text.Size() < 3 || text[0] != '/' || text[1] != '/' || text[2] == '/')
	{
		return false;
	}

	const size_t server_end = FindSegmentEnd(text, 2);
	size_t root_end = server_end;

	if (server_end < text.Size())
	{
		const size_t share_end = FindSegmentEnd(text, server_end + 1);

		if (IsRealName(text.Substring(server_end + 1, share_end - server_end - 1)))
		{
			root_end = share_end;
		}
	}

	out_root.Text = text.Substring(0, root_end);
	out_root.Length = root_end;
	out_root.bFixed = true;

	return true;
}

PathRoot ReadPathRoot(StringView text)
{
	PathRoot root;

	if (ReadNetworkRoot(text, root))
	{
		return root;
	}

	if (!text.IsEmpty() && text[0] == '/')
	{
		root.Text = "/";
		root.Length = 1;
		root.bFixed = true;
	}
	else if (text.Size() >= 2 && IsAsciiLetter(text[0]) && text[1] == ':')
	{
		root.bFixed = text.Size() > 2 && text[2] == '/';
		root.Length = root.bFixed ? 3 : 2;
		root.Text = text.Substring(0, root.Length);
	}

	return root;
}

bool IsReservedDeviceName(StringView part)
{
	size_t stem_size = part.Size();

	for (size_t index = 0; index < part.Size(); ++index)
	{
		if (part[index] == '.')
		{
			stem_size = index;

			break;
		}
	}

	const String key = MakePathKey(part.Substring(0, stem_size));
	const StringView stem = key.View();

	if (stem == StringView("con") ||
	    stem == StringView("prn") ||
	    stem == StringView("aux") ||
	    stem == StringView("nul"))
	{
		return true;
	}

	if (stem.Size() == 4 && (stem.StartsWith(StringView("com")) || stem.StartsWith(StringView("lpt"))))
	{
		return stem[3] >= '1' && stem[3] <= '9';
	}

	return false;
}

bool IsForbiddenCharacter(uint32 code_point)
{
	if (code_point < 0x20 || code_point == 0x7F)
	{
		return true;
	}

	return code_point == '<' ||
	       code_point == '>' ||
	       code_point == '"' ||
	       code_point == '|' ||
	       code_point == '?' ||
	       code_point == '*' ||
	       code_point == ':';
}

} // namespace

String JoinPath(StringView folder, StringView relative)
{
	if (folder.IsEmpty())
	{
		return relative;
	}

	if (folder.EndsWith(StringView("/")))
	{
		return Format("{}{}", folder, relative);
	}

	return Format("{}/{}", folder, relative);
}

String NormalizeSlashes(StringView path)
{
	String result(path);

	for (size_t index = 0; index < result.Size(); ++index)
	{
		if (result.Data()[index] == '\\')
		{
			result.Data()[index] = '/';
		}
	}

	return result;
}

bool IsAbsolutePath(StringView path)
{
	const String slashed = NormalizeSlashes(path);

	return ReadPathRoot(slashed.View()).bFixed;
}

bool IsPathInsideFolder(StringView path, StringView folder)
{
	const String path_key = MakePathKey(CollapseDotSegments(path).View());
	String folder_key = MakePathKey(CollapseDotSegments(folder).View());

	if (folder_key.IsEmpty())
	{
		const StringView view = path_key.View();

		return !view.IsEmpty() && !IsAbsolutePath(view) && view != StringView("..") && !view.StartsWith("../");
	}

	if (!folder_key.View().EndsWith("/"))
	{
		folder_key.Append(StringView("/"));
	}

	return path_key.Size() > folder_key.Size() && path_key.View().StartsWith(folder_key.View());
}

bool IsUsablePath(StringView path)
{
	return IsValidUtf8(path) && !HasNullCharacter(path);
}

String ResolveRelativeToFile(StringView including_file, StringView path)
{
	if (IsAbsolutePath(path))
	{
		return CollapseDotSegments(path);
	}

	return CollapseDotSegments(JoinPath(FolderOf(NormalizeSlashes(including_file).View()), path).View());
}

String CollapseDotSegments(StringView path)
{
	const String slashed = NormalizeSlashes(path);
	const StringView text = slashed.View();
	const PathRoot root = ReadPathRoot(text);
	String result = root.Text;
	Array<StringView> parts;
	size_t start = root.Length;

	while (start <= text.Size())
	{
		const size_t end = FindSegmentEnd(text, start);
		const StringView part = text.Substring(start, end - start);
		start = end + 1;

		if (part.IsEmpty() || part == StringView("."))
		{
			continue;
		}

		if (part != StringView(".."))
		{
			parts.PushBack(part);
		}
		else if (!parts.IsEmpty() && parts[parts.Size() - 1] != StringView(".."))
		{
			parts.PopBack();
		}
		else if (!root.bFixed)
		{
			parts.PushBack(part);
		}
	}

	for (size_t index = 0; index < parts.Size(); ++index)
	{
		const bool needs_slash = !result.IsEmpty() && result.View()[result.Size() - 1] != '/';

		if (needs_slash && (index > 0 || root.bFixed))
		{
			result.Append(StringView("/"));
		}

		result.Append(parts[index]);
	}

	return result;
}

StringView FolderOf(StringView path)
{
	return path.Substring(0, FileNameStart(path));
}

StringView FileNameOf(StringView path)
{
	return path.Substring(FileNameStart(path));
}

StringView TrimSlashes(StringView path)
{
	while (!path.IsEmpty() && path[0] == '/')
	{
		path = path.Substring(1);
	}

	while (!path.IsEmpty() && path[path.Size() - 1] == '/')
	{
		path = path.Substring(0, path.Size() - 1);
	}

	return path;
}

StringView StemOf(StringView path)
{
	const StringView file_name = FileNameOf(path);
	const size_t dot = file_name.FindLast('.');

	if (dot == kInvalidIndex || dot == 0 || file_name == StringView(".."))
	{
		return file_name;
	}

	return file_name.Substring(0, dot);
}

String ReplacePathExtension(StringView path, StringView extension)
{
	return Format("{}{}{}", FolderOf(path), StemOf(path), extension);
}

Result<String> NormalizeRelativePath(StringView path)
{
	if (!IsValidUtf8(path))
	{
		return Error("The path is not valid UTF-8");
	}

	const String slashed = NormalizeSlashes(path);
	const StringView text = slashed.View();

	if (text.IsEmpty())
	{
		return Error("The path is empty");
	}

	if (text[0] == '/')
	{
		return Error(Format("{} is not a relative path", path));
	}

	String result;
	size_t start = 0;

	while (start <= text.Size())
	{
		size_t end = start;

		while (end < text.Size() && text[end] != '/')
		{
			++end;
		}

		const StringView part = text.Substring(start, end - start);

		if (part.IsEmpty() || part == StringView(".") || part == StringView(".."))
		{
			return Error(Format("{} has an empty, . or .. part", path));
		}

		if (part[part.Size() - 1] == '.' || part[part.Size() - 1] == ' ')
		{
			return Error(Format("{} has a part that ends in a dot or a space", path));
		}

		if (IsReservedDeviceName(part))
		{
			return Error(Format("{} has a part that is a reserved device name", path));
		}

		size_t index = 0;
		uint32 code_point = 0;

		while (index < part.Size())
		{
			(void)ReadUtf8CodePoint(part, index, code_point);

			if (IsForbiddenCharacter(code_point))
			{
				return Error(Format("{} has a character that can't be in a file name", path));
			}
		}

		if (!result.IsEmpty())
		{
			result.Append(StringView("/"));
		}

		result.Append(part);
		start = end + 1;
	}

	return result;
}

String MakePathKey(StringView path)
{
	return ToLowerAscii(path);
}

String MakeSafeFileName(StringView name, StringView fallback)
{
	String result;

	for (const char ch : name)
	{
		if (IsAsciiLetter(ch) || IsDigitCharacter(ch) || ch == '_' || ch == '-' || ch == ' ')
		{
			result += ch;
		}
		else if (!result.IsEmpty() && result.View()[result.Size() - 1] != '_')
		{
			result += '_';
		}
	}

	const StringView trimmed = result.View().Trimmed();

	if (trimmed.IsEmpty())
	{
		return fallback;
	}

	if (IsReservedFileName(trimmed))
	{
		return Format("{}_", trimmed);
	}

	return trimmed;
}

} // namespace CR
