// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Pancake/InstalledPancake.hpp>

#include <Core/CDF/NodeWriter.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Pancake/PancakeDocument.hpp>
#include <Crumb/Common/Depot/PancakeSpec.hpp>

#include <limits>
#include <utility>

namespace CR {

using namespace PancakeDetail;

namespace {

constexpr StringView kObjectName = "InstalledPancake";

CDFNode MakeString(StringView text)
{
	return CDFNode::MakeLiteral(ECDFNodeType::String, text);
}

CDFNode MakeInteger(uint64 value)
{
	return CDFNode::MakeLiteral(ECDFNodeType::Integer, Format("{}", value).View());
}

Result<> ReadMember(const CDFMember& member, InstalledPancake& pancake)
{
	const StringView name = member.Name.View();

	if (name == "Server")
	{
		CR_TRY_ASSIGN(pancake.Server, ReadText(member));
	}
	else if (name == "Stack")
	{
		CR_TRY_ASSIGN(pancake.Stack, ReadText(member));
	}
	else if (name == "Version")
	{
		CR_TRY_ASSIGN(pancake.Version, ReadText(member));
	}
	else if (name == "Number")
	{
		CR_TRY_ASSIGN(const uint64 number, ReadNumber(member));

		if (number > std::numeric_limits<uint32>::max())
		{
			return MakeLocatedError(member.Location, "Number is {}, too large for a pancake", number);
		}

		pancake.Number = static_cast<uint32>(number);
	}
	else if (name == "Change")
	{
		CR_TRY_ASSIGN(const uint64 change, ReadNumber(member));
		pancake.Change = ChangeId(change);
	}
	else if (name == "Run")
	{
		CR_TRY_ASSIGN(pancake.Run, ReadRelativePath(member));
	}
	else if (name == "Files")
	{
		CR_TRY_ASSIGN(pancake.Files, ReadTextList(member));
	}
	else
	{
		return MakeLocatedError(member.Location, "{} is not a setting of an installed pancake", name);
	}

	return {};
}

} // namespace

Result<InstalledPancake> InstalledPancake::Parse(StringView text, StringView file_name)
{
	CR_TRY_ASSIGN(const CDFDocument document, ReadObjectDocument(text, file_name, kObjectName));
	InstalledPancake pancake;

	for (const CDFMember& member : GetDocumentObject(document).Members)
	{
		CR_TRY(ReadMember(member, pancake));
	}

	Result<> valid = ValidateStackName(pancake.Stack.View());

	if (valid)
	{
		valid = ValidatePancakeVersion(pancake.Version.View());
	}

	if (!valid)
	{
		return CR_MAKE_ERROR("{}: error: {}", file_name, valid.error().Message());
	}

	return pancake;
}

Result<Optional<InstalledPancake>> InstalledPancake::Load(StringView folder)
{
	const String path = JoinPath(folder, kFileName);

	if (!FileExists(path.View()))
	{
		return Optional<InstalledPancake>();
	}

	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(path.View()));
	CR_TRY_ASSIGN(
		InstalledPancake pancake,
		Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), path.View()));

	return Optional<InstalledPancake>(std::move(pancake));
}

String InstalledPancake::ToText() const
{
	CDFNode object;
	object.Type = ECDFNodeType::Object;
	object.Text = kObjectName;
	object.SetMember("Server", MakeString(Server.View()));
	object.SetMember("Stack", MakeString(Stack.View()));
	object.SetMember("Version", MakeString(Version.View()));
	object.SetMember("Number", MakeInteger(Number));
	object.SetMember("Change", MakeInteger(static_cast<uint64>(Change)));

	if (!Run.IsEmpty())
	{
		object.SetMember("Run", MakeString(Run.View()));
	}

	CDFNode files;
	files.Type = ECDFNodeType::Array;

	for (const String& file : Files)
	{
		files.AddElement(MakeString(file.View()));
	}

	object.SetMember("Files", std::move(files));

	String text;
	WriteCDFNode(object, 0, text);
	text.Append("\n");

	return text;
}

Result<> InstalledPancake::Save(StringView folder) const
{
	return WriteTextFileAtomically(JoinPath(folder, kFileName).View(), ToText().View());
}

bool InstalledPancake::IsSamePancake(const InstalledPancake& other) const
{
	return Server == other.Server &&
	       EqualsIgnoreAsciiCase(Stack.View(), other.Stack.View()) &&
	       EqualsIgnoreAsciiCase(Version.View(), other.Version.View()) &&
	       Number == other.Number &&
	       Change == other.Change;
}

} // namespace CR
