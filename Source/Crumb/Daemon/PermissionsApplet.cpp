// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/PermissionsApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/CDF/CDFDocument.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Common/Depot/Permissions.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR::Daemon {

namespace {

constexpr StringView kPermissionsEntry = "Permissions";

Arg<String> gArgPermissionsRoot("PermissionsApplet.Root", "", "The server root whose permissions to show or replace");
Arg<String> gArgPermissionsFile("PermissionsApplet.File", "", "A CDF file whose Permissions array replaces the server's");

} // namespace

Result<PermissionsTable> ParsePermissionsText(StringView text, StringView file_name)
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

		if (top.Name != kPermissionsEntry || value.Type != ECDFNodeType::Array || rows != nullptr)
		{
			return CR_MAKE_ERROR(
				"{}: a permissions file holds one Permissions = [ ] entry and nothing else",
				file_name);
		}

		rows = &value;
	}

	if (rows == nullptr)
	{
		return CR_MAKE_ERROR("{}: there is no Permissions = [ ] entry", file_name);
	}

	PermissionsTable permissions;

	for (const UniquePtr<CDFNode>& element : rows->Elements)
	{
		const CDFNode& row = element->Resolve();

		if (row.Type != ECDFNodeType::Object || row.IsTypedObject())
		{
			return CR_MAKE_ERROR(
				"{}:{}: each permission row is an object such as {{ User = \"admin\", Level = \"Admin\", Pattern = \"//...\" }}",
				file_name,
				row.Location.Line);
		}

		bool has_user = false;
		bool has_group = false;
		bool has_level = false;
		bool has_pattern = false;
		StringView subject;
		StringView level;
		StringView pattern;

		for (const CDFMember& member : row.Members)
		{
			const CDFNode& value = member.pValue->Resolve();

			if (member.Name == "User")
			{
				if (has_user || (value.Type != ECDFNodeType::String && value.Type != ECDFNodeType::Ident))
				{
					return CR_MAKE_ERROR("{}:{}: User must be a quoted name such as \"admin\" or \"*\"", file_name, member.Location.Line);
				}

				has_user = true;
				subject = value.Text.View();
			}
			else if (member.Name == "Group")
			{
				if (has_group || (value.Type != ECDFNodeType::String && value.Type != ECDFNodeType::Ident))
				{
					return CR_MAKE_ERROR("{}:{}: Group must be a quoted name", file_name, member.Location.Line);
				}

				has_group = true;
				subject = value.Text.View();
			}
			else if (member.Name == "Level")
			{
				if (has_level || (value.Type != ECDFNodeType::String && value.Type != ECDFNodeType::Ident))
				{
					return CR_MAKE_ERROR("{}:{}: Level must be None, Read, Write or Admin", file_name, member.Location.Line);
				}

				has_level = true;
				level = value.Text.View();
			}
			else if (member.Name == "Pattern")
			{
				if (has_pattern || value.Type != ECDFNodeType::String)
				{
					return CR_MAKE_ERROR("{}:{}: Pattern must be a quoted depot pattern such as \"//...\"", file_name, member.Location.Line);
				}

				has_pattern = true;
				pattern = value.Text.View();
			}
			else
			{
				return CR_MAKE_ERROR(
					"{}:{}: unknown permission field '{}' (expected User or Group, Level, Pattern)",
					file_name,
					member.Location.Line,
					member.Name);
			}
		}

		if (has_user == has_group)
		{
			return CR_MAKE_ERROR(
				"{}:{}: each permission row needs either User or Group, not both",
				file_name,
				row.Location.Line);
		}

		if (!has_level)
		{
			return CR_MAKE_ERROR("{}:{}: permission row is missing Level", file_name, row.Location.Line);
		}

		if (!has_pattern)
		{
			return CR_MAKE_ERROR("{}:{}: permission row is missing Pattern", file_name, row.Location.Line);
		}

		Result<> added = permissions.AddRow(subject, has_group, level, pattern);

		if (!added.has_value())
		{
			return CR_MAKE_ERROR("{}:{}: {}", file_name, row.Location.Line, added.error().Message());
		}
	}

	return permissions;
}

String FormatPermissionsText(const PermissionsTable& permissions)
{
	String text(Format("{} = [\n", kPermissionsEntry));

	for (const PermissionRow& row : permissions.Rows())
	{
		const StringView kind = row.bIsGroup ? StringView("Group") : StringView("User");
		text.Append(
			Format(
				"\t{{ {} = \"{}\", Level = \"{}\", Pattern = \"{}\" }}\n",
				kind,
				row.Subject,
				FormatPermissionLevel(row.Level),
				row.Pattern.View())
				.View());
	}

	text.Append("]\n");

	return text;
}

Result<void> PermissionsApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "permissions -Root <folder> [-File <path>]"));

	Depot depot;
	CR_TRY(OpenRootDepot(depot, gArgPermissionsRoot.Get().View(), "permissions"));

	if (gArgPermissionsFile.IsSet())
	{
		const String& file = gArgPermissionsFile.Get();

		if (file.IsEmpty())
		{
			return CR_MAKE_ERROR("crumbd permissions -File needs a path");
		}

		Result<ByteBuffer> bytes = ReadFileBytes(file.View());

		if (!bytes.has_value())
		{
			return CR_MAKE_ERROR("The permissions file {} can't be read: {}", file, bytes.error().Message());
		}

		const StringView text(reinterpret_cast<const char*>(bytes->Data()), bytes->Size());
		CR_TRY_ASSIGN(const PermissionsTable table, ParsePermissionsText(text, file.View()));
		CR_TRY(depot.SetPermissions(table));
	}

	CR_TRY_ASSIGN(const PermissionsTable stored, depot.GetPermissions());
	depot.Close();

	return File::StandardOutput().Write(FormatPermissionsText(stored).View());
}

CR_DEFINE_APPLET(PermissionsApplet)

} // namespace CR::Daemon
