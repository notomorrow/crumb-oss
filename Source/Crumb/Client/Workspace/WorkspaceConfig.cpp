// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>

#include <Core/CDF/CDFDocument.hpp>
#include <Core/CDF/NodeWriter.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>

#include <utility>

namespace CR {

namespace {

constexpr StringView kObjectName = "Workspace";

template <typename... Args>
Error MakeLocatedError(const SourceLocation& location, std::format_string<Args...> format, Args&&... args)
{
	return Error(Format(
		"{}:{}:{}: error: {}",
		location.GetFileName(),
		location.Line,
		location.Column,
		Format(format, std::forward<Args>(args)...)));
}

Result<String> ReadString(const CDFMember& member)
{
	const CDFNode& value = member.pValue->Resolve();

	if (value.Type != ECDFNodeType::String && value.Type != ECDFNodeType::Ident)
	{
		return MakeLocatedError(member.Location, "{} must be a string", member.Name);
	}

	return value.Text;
}

Result<uint64> ReadCount(const CDFMember& member, StringView name, uint64 min, uint64 max)
{
	const CDFNode& value = member.pValue->Resolve();
	int64 number = 0;

	if (value.Type != ECDFNodeType::Integer || !value.TryReadNumber(number))
	{
		return MakeLocatedError(member.Location, "{} must be a whole number", name);
	}

	if (number < 0 || static_cast<uint64>(number) < min || static_cast<uint64>(number) > max)
	{
		return MakeLocatedError(member.Location, "{} is {}, outside {} to {}", name, number, min, max);
	}

	return static_cast<uint64>(number);
}

Result<> ReadView(const CDFMember& member, WorkspaceView& out_view)
{
	const CDFNode& value = member.pValue->Resolve();

	if (value.Type != ECDFNodeType::Array)
	{
		return MakeLocatedError(member.Location, "View must be a list of strings");
	}

	out_view = WorkspaceView();

	for (const UniquePtr<CDFNode>& element : value.Elements)
	{
		const CDFNode& line = element->Resolve();

		if (line.Type != ECDFNodeType::String)
		{
			return MakeLocatedError(element->Location, "Each line of View must be a string");
		}

		Result<> added = out_view.AddLine(line.Text.View());

		if (!added)
		{
			return MakeLocatedError(element->Location, "{}", added.error().Message());
		}
	}

	return {};
}

Result<> ReadGroup(const CDFMember& member, WorkspaceConfig& config)
{
	const CDFNode& value = member.pValue->Resolve();

	if (value.Type != ECDFNodeType::Object || value.IsTypedObject())
	{
		return MakeLocatedError(member.Location, "{} must be an object such as {{ Name = value }}", member.Name);
	}

	for (const CDFMember& setting : value.Members)
	{
		const String full_name = Format("{}.{}", member.Name, setting.Name);

		if (full_name == "Transfer.Connections")
		{
			CR_TRY_ASSIGN(
				const uint64 connections,
				ReadCount(setting, full_name.View(), 1, WorkspaceConfig::kMaxTransferConnections));
			config.TransferConnections = static_cast<uint32>(connections);
		}
		else if (full_name == "Cache.MaxSize")
		{
			CR_TRY_ASSIGN(config.CacheMaxSize, ReadCount(setting, full_name.View(), 0, ~uint64(0) >> 1));
		}
		else
		{
			return MakeLocatedError(setting.Location, "{} is not a workspace setting", full_name);
		}
	}

	return {};
}

Result<> ReadMember(const CDFMember& member, WorkspaceConfig& config)
{
	const StringView name = member.Name.View();

	if (name == "Server")
	{
		CR_TRY_ASSIGN(config.Server, ReadString(member));
	}
	else if (name == "Name")
	{
		CR_TRY_ASSIGN(config.Name, ReadString(member));
	}
	else if (name == "Stream")
	{
		CR_TRY_ASSIGN(config.Stream, ReadString(member));
	}
	else if (name == "View")
	{
		CR_TRY(ReadView(member, config.View));
	}
	else if (name == "LineEndings")
	{
		CR_TRY_ASSIGN(const String text, ReadString(member));
		Result<ELineEndings> line_endings = ParseLineEndings(text.View());

		if (!line_endings)
		{
			return MakeLocatedError(member.Location, "{}", line_endings.error().Message());
		}

		config.LineEndings = *line_endings;
	}
	else if (name == "Transfer" || name == "Cache")
	{
		CR_TRY(ReadGroup(member, config));
	}
	else if (name == "MergeTools")
	{
		const CDFNode& value = member.pValue->Resolve();

		if (value.Type != ECDFNodeType::Object || value.IsTypedObject())
		{
			return MakeLocatedError(member.Location, "MergeTools must be an object such as {{ \"*.level\" = \"...\" }}");
		}

		config.MergeTools.Clear();

		for (const CDFMember& entry : value.Members)
		{
			CR_TRY_ASSIGN(const String command, ReadString(entry));
			config.MergeTools.PushBack(MergeToolEntry{entry.Name, command});
		}
	}
	else
	{
		return MakeLocatedError(member.Location, "{} is not a workspace setting", name);
	}

	return {};
}

CDFNode MakeString(StringView text)
{
	return CDFNode::MakeLiteral(ECDFNodeType::String, text);
}

CDFNode MakeInteger(uint64 value)
{
	return CDFNode::MakeLiteral(ECDFNodeType::Integer, Format("{}", value).View());
}

CDFNode MakeGroup(StringView name, uint64 value)
{
	CDFNode group;
	group.Type = ECDFNodeType::Object;
	group.SetMember(name, MakeInteger(value));

	return group;
}

} // namespace

Result<ELineEndings> ParseLineEndings(StringView text)
{
	if (EqualsIgnoreAsciiCase(text, "LF"))
	{
		return ELineEndings::LF;
	}

	if (EqualsIgnoreAsciiCase(text, "CRLF"))
	{
		return ELineEndings::CRLF;
	}

	if (EqualsIgnoreAsciiCase(text, "Native"))
	{
		return ELineEndings::Native;
	}

	return CR_MAKE_ERROR("LineEndings is '{}', which isn't LF, CRLF or Native", text);
}

StringView FormatLineEndings(ELineEndings line_endings)
{
	switch (line_endings)
	{
	case ELineEndings::LF:
		return "LF";
	case ELineEndings::CRLF:
		return "CRLF";
	case ELineEndings::Native:
		break;
	}

	return "Native";
}

Result<> ValidateStreamRoot(StringView stream)
{
	Result<DepotPath> path = DepotPath::FromParts(stream, "x");

	if (!path || path->StreamRoot() != stream)
	{
		return CR_MAKE_ERROR("'{}' is not a stream, which is written //Depot/Stream", stream);
	}

	return {};
}

Result<WorkspaceConfig> WorkspaceConfig::Parse(StringView text, StringView file_name)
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

	WorkspaceConfig config;
	bool found = false;
	bool has_view = false;

	for (const CDFMember& top : document.Root.Members)
	{
		const CDFNode& value = top.pValue->Resolve();

		if (!top.Name.IsEmpty() || !value.IsTypedObject() || value.Text != kObjectName || found)
		{
			return MakeLocatedError(top.Location, "Workspace.cdf holds one Workspace {{ }} object and nothing else");
		}

		found = true;

		for (const CDFMember& member : value.Members)
		{
			CR_TRY(ReadMember(member, config));
			has_view = has_view || member.Name == "View";
		}
	}

	if (!found)
	{
		return CR_MAKE_ERROR("{}: error: there is no Workspace {{ }} object", file_name);
	}

	if (!has_view)
	{
		CR_TRY(config.View.AddLine("..."));
	}

	Result<> valid = config.Validate();

	if (!valid)
	{
		return CR_MAKE_ERROR("{}: error: {}", file_name, valid.error().Message());
	}

	return config;
}

Result<WorkspaceConfig> WorkspaceConfig::Load(StringView path)
{
	Result<ByteBuffer> bytes = ReadFileBytes(path);

	if (!bytes)
	{
		return CR_MAKE_ERROR("Can't read the workspace config {}: {}", path, bytes.error().Message());
	}

	return Parse(StringView(reinterpret_cast<const char*>(bytes->Data()), bytes->Size()), path);
}

Result<> WorkspaceConfig::Validate() const
{
	if (Server.IsEmpty())
	{
		return CR_MAKE_ERROR("Server is missing");
	}

	Result<> name_valid = ValidatePathSegment(Name.View());

	if (!name_valid)
	{
		return CR_MAKE_ERROR("Name '{}' isn't a valid workspace name: {}", Name, name_valid.error().Message());
	}

	CR_TRY(ValidateStreamRoot(Stream.View()));

	if (TransferConnections < 1 || TransferConnections > kMaxTransferConnections)
	{
		return CR_MAKE_ERROR("Transfer.Connections is {}, outside 1 to {}", TransferConnections, kMaxTransferConnections);
	}

	return {};
}

String WorkspaceConfig::ToText() const
{
	CDFNode object;
	object.Type = ECDFNodeType::Object;
	object.Text = kObjectName;
	object.SetMember("Server", MakeString(Server.View()));
	object.SetMember("Name", MakeString(Name.View()));
	object.SetMember("Stream", MakeString(Stream.View()));

	CDFNode view;
	view.Type = ECDFNodeType::Array;

	for (size_t index = 0; index < View.Lines().Size(); ++index)
	{
		view.AddElement(MakeString(View.FormatLine(index).View()));
	}

	object.SetMember("View", std::move(view));
	object.SetMember("LineEndings", MakeString(FormatLineEndings(LineEndings)));

	if (TransferConnections != kDefaultTransferConnections)
	{
		object.SetMember("Transfer", MakeGroup("Connections", TransferConnections));
	}

	if (CacheMaxSize != kDefaultCacheMaxSize)
	{
		object.SetMember("Cache", MakeGroup("MaxSize", CacheMaxSize));
	}

	if (!MergeTools.IsEmpty())
	{
		CDFNode tools;
		tools.Type = ECDFNodeType::Object;

		for (const MergeToolEntry& entry : MergeTools)
		{
			tools.SetMember(entry.Pattern.View(), MakeString(entry.Command.View()));
		}

		object.SetMember("MergeTools", std::move(tools));
	}

	String text;
	WriteCDFNode(object, 0, text);
	text.Append("\n");

	return text;
}

Result<> WorkspaceConfig::Save(StringView path) const
{
	CR_TRY(Validate());

	return WriteTextFileAtomically(path, ToText().View());
}

StringView WorkspaceConfig::FindMergeTool(StringView stream_path) const
{
	StringView matched;

	for (const MergeToolEntry& entry : MergeTools)
	{
		if (entry.Pattern.IsEmpty() || entry.Command.IsEmpty())
		{
			continue;
		}

		if (entry.Pattern.View() == "*")
		{
			matched = entry.Command.View();
			continue;
		}

		const String pattern_text = entry.Pattern.View().Contains("/") || entry.Pattern.View().Contains("...")
			? entry.Pattern
			: Format(".../{}", entry.Pattern);

		if (Result<PathPattern> parsed = PathPattern::Parse(pattern_text.View()); parsed && parsed->Matches(stream_path))
		{
			matched = entry.Command.View();
		}
	}

	return matched;
}

} // namespace CR
