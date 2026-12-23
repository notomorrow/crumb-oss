// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/TypeMapApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/CDF/CDFDocument.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Common/Depot/TypeMap.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR::Daemon {

namespace {

constexpr StringView kTypeMapEntry = "TypeMap";

Arg<String> gArgTypeMapRoot("TypeMapApplet.Root", "", "The server root whose type map to show or replace");
Arg<String> gArgTypeMapFile("TypeMapApplet.File", "", "A CDF file whose TypeMap replaces the server's");

} // namespace

Result<TypeMap> ParseTypeMapText(StringView text, StringView file_name)
{
	ErrorList errors;
	const CDFDocument document = ReadCDFDocument(text, file_name, errors);

	if (errors.HasErrors())
	{
		String message = errors.ToString();

		while (message.View().EndsWith("\n"))
		{
			message.Truncate(message.Size() - 1);
		}

		return Error(std::move(message));
	}

	const CDFNode* rows = nullptr;

	for (const CDFMember& top : document.Root.Members)
	{
		const CDFNode& value = top.pValue->Resolve();

		if (top.Name != kTypeMapEntry || value.Type != ECDFNodeType::Object || value.IsTypedObject() || rows != nullptr)
		{
			return CR_MAKE_ERROR("{}: a type map file holds one TypeMap = {{ }} entry and nothing else", file_name);
		}

		rows = &value;
	}

	if (rows == nullptr)
	{
		return CR_MAKE_ERROR("{}: there is no TypeMap = {{ }} entry", file_name);
	}

	TypeMap type_map;

	for (const CDFMember& row : rows->Members)
	{
		const CDFNode& type = row.pValue->Resolve();

		if (type.Type != ECDFNodeType::String)
		{
			return CR_MAKE_ERROR(
				"{}:{}: the type of {} is written as a quoted type, such as \"Binary+Exclusive\"",
				file_name,
				row.Location.Line,
				row.Name);
		}

		Result<> added = type_map.AddRow(row.Name.View(), type.Text.View());

		if (!added.has_value())
		{
			return CR_MAKE_ERROR("{}:{}: {}", file_name, row.Location.Line, added.error().Message());
		}
	}

	return type_map;
}

String FormatTypeMapText(const TypeMap& type_map)
{
	String text(Format("{} = {{\n", kTypeMapEntry));

	for (const TypeMapRow& row : type_map.Rows())
	{
		text.Append(Format("\t\"{}\" = \"{}\"\n", row.Pattern.View(), row.Type.ToString()).View());
	}

	text.Append("}\n");

	return text;
}

Result<void> TypeMapApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "typemap -Root <folder> [-File <path>]"));

	Depot depot;
	CR_TRY(OpenRootDepot(depot, gArgTypeMapRoot.Get().View(), "typemap"));

	if (gArgTypeMapFile.IsSet())
	{
		const String& file = gArgTypeMapFile.Get();

		if (file.IsEmpty())
		{
			return CR_MAKE_ERROR("crumbd typemap -File needs a path");
		}

		Result<ByteBuffer> bytes = ReadFileBytes(file.View());

		if (!bytes.has_value())
		{
			return CR_MAKE_ERROR("The type map file {} can't be read: {}", file, bytes.error().Message());
		}

		const StringView text(reinterpret_cast<const char*>(bytes->Data()), bytes->Size());
		CR_TRY_ASSIGN(const TypeMap type_map, ParseTypeMapText(text, file.View()));
		CR_TRY(depot.SetTypeMap(type_map));
	}

	CR_TRY_ASSIGN(const TypeMap stored, depot.GetTypeMap());
	depot.Close();

	return File::StandardOutput().Write(FormatTypeMapText(stored).View());
}

CR_DEFINE_APPLET(TypeMapApplet)

} // namespace CR::Daemon
