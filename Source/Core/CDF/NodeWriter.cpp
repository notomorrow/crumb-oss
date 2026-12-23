// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/CDF/NodeWriter.hpp>

#include <Core/CDF/CDFDocument.hpp>

#include <Core/Format.hpp>
#include <Core/TextParsing.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>

namespace CR {

namespace {

constexpr size_t kMaxInlineMembers = 4;
constexpr size_t kMaxInlineNumbers = 8;

constexpr StringView kLiteralWords[] = {"true", "false", "True", "False", "null", "inf", "nan"};

void AppendQuoted(StringView text, String& out_text)
{
	out_text.Append(StringView("\""));

	for (size_t index = 0; index < text.Size(); ++index)
	{
		switch (text[index])
		{
		case '"':
			out_text.Append(StringView("\\\""));
			break;
		case '\\':
			out_text.Append(StringView("\\\\"));
			break;
		case '\n':
			out_text.Append(StringView("\\n"));
			break;
		case '\r':
			out_text.Append(StringView("\\r"));
			break;
		case '\t':
			out_text.Append(StringView("\\t"));
			break;
		case '\b':
			out_text.Append(StringView("\\b"));
			break;
		case '\f':
			out_text.Append(StringView("\\f"));
			break;
		default:
			out_text.Append(text.Substring(index, 1));
			break;
		}
	}

	out_text.Append(StringView("\""));
}

void AppendMemberName(StringView name, String& out_text)
{
	if (IsValidCDFIdentifier(name) || IsCDFSectionName(name))
	{
		out_text.Append(name);
	}
	else
	{
		AppendQuoted(name, out_text);
	}
}

void AppendIndent(int32 indent, String& out_text)
{
	for (int32 level = 0; level < indent; ++level)
	{
		out_text.Append(StringView("    "));
	}
}

bool IsNumber(const CDFNode& node)
{
	return node.Type == ECDFNodeType::Integer || node.Type == ECDFNodeType::Float;
}

bool IsInline(const CDFNode& node);

bool IsInlineObject(const CDFNode& node)
{
	if (node.Members.Size() > kMaxInlineMembers)
	{
		return false;
	}

	for (const CDFMember& member : node.Members)
	{
		if (!IsInline(*member.pValue))
		{
			return false;
		}
	}

	return true;
}

bool IsInline(const CDFNode& node)
{
	switch (node.Type)
	{
	case ECDFNodeType::Object:
		return IsInlineObject(node);
	case ECDFNodeType::Array:
		return node.Elements.Size() <= kMaxInlineNumbers &&
		       std::all_of(node.Elements.begin(), node.Elements.end(), [](const UniquePtr<CDFNode>& element) {
				   return IsNumber(*element);
			   });
	default:
		return true;
	}
}

void WriteList(const CDFNode& node, int32 indent, StringView open, StringView close, String& out_text)
{
	out_text.Append(open);

	for (size_t index = 0; index < node.Elements.Size(); ++index)
	{
		if (index > 0)
		{
			out_text.Append(StringView(", "));
		}

		WriteCDFNode(*node.Elements[index], indent, out_text);
	}

	out_text.Append(close);
}

void WriteObject(const CDFNode& node, int32 indent, String& out_text)
{
	if (node.IsTypedObject())
	{
		out_text.Append(node.Text.View());
		out_text.Append(StringView(" "));

		if (node.Header.HasValue())
		{
			if (node.Header->Is(ETokenClass::String))
			{
				AppendQuoted(node.Header->Value.View(), out_text);
			}
			else
			{
				out_text.Append(node.Header->Value.View());
			}

			out_text.Append(StringView(" "));
		}
	}

	if (node.Members.IsEmpty())
	{
		out_text.Append(StringView("{}"));
		return;
	}

	const bool one_line = IsInlineObject(node);
	out_text.Append(one_line ? StringView("{ ") : StringView("{\n"));

	for (size_t index = 0; index < node.Members.Size(); ++index)
	{
		const CDFMember& member = node.Members[index];

		if (one_line && index > 0)
		{
			out_text.Append(StringView(", "));
		}
		else if (!one_line)
		{
			AppendIndent(indent + 1, out_text);
		}

		AppendMemberName(member.Name.View(), out_text);
		out_text.Append(StringView(" = "));
		WriteCDFNode(*member.pValue, indent + 1, out_text);

		if (!one_line)
		{
			out_text.Append(StringView("\n"));
		}
	}

	if (one_line)
	{
		out_text.Append(StringView(" }"));
	}
	else
	{
		AppendIndent(indent, out_text);
		out_text.Append(StringView("}"));
	}
}

void WriteArray(const CDFNode& node, int32 indent, String& out_text)
{
	if (node.Elements.IsEmpty())
	{
		out_text.Append(StringView("[]"));
		return;
	}

	if (IsInline(node))
	{
		WriteList(node, indent, "[", "]", out_text);
		return;
	}

	out_text.Append(StringView("[\n"));

	for (const UniquePtr<CDFNode>& element : node.Elements)
	{
		AppendIndent(indent + 1, out_text);
		WriteCDFNode(*element, indent + 1, out_text);
		out_text.Append(StringView("\n"));
	}

	AppendIndent(indent, out_text);
	out_text.Append(StringView("]"));
}

template <typename T>
String FormatFloat(T value)
{
	if (std::isnan(value))
	{
		return "nan";
	}

	if (std::isinf(value))
	{
		return String(value < 0 ? "-inf" : "inf");
	}

	char buffer[64];
	const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof(buffer), value);

	return StringView(buffer, static_cast<size_t>(result.ptr - buffer));
}

} // namespace

bool IsValidCDFIdentifier(StringView text)
{
	if (!IsIdentifier(text))
	{
		return false;
	}

	return std::none_of(std::begin(kLiteralWords), std::end(kLiteralWords), [text](StringView literal) {
		return text == literal;
	});
}

void WriteCDFNode(const CDFNode& node, int32 indent, String& out_text)
{
	switch (node.Type)
	{
	case ECDFNodeType::String:
		AppendQuoted(node.Text.View(), out_text);
		break;
	case ECDFNodeType::Object:
		WriteObject(node, indent, out_text);
		break;
	case ECDFNodeType::Array:
		WriteArray(node, indent, out_text);
		break;
	case ECDFNodeType::Tuple:
		WriteList(node, indent, "(", ")", out_text);
		break;
	case ECDFNodeType::Call:
		out_text.Append(node.Text.View());
		WriteList(node, indent, "(", ")", out_text);
		break;
	case ECDFNodeType::Expression:
		for (size_t index = 0; index < node.Elements.Size(); ++index)
		{
			if (index > 0)
			{
				out_text.Append(StringView(" | "));
			}

			WriteCDFNode(*node.Elements[index], indent, out_text);
		}

		break;
	case ECDFNodeType::None:
		out_text.Append(StringView("null"));
		break;
	default:
		out_text.Append(node.Text.View());
		break;
	}
}

String WriteCDFDocument(const CDFDocument& document)
{
	String text;

	if (document.FormatVersion != 0 || !document.TypeVersions.IsEmpty())
	{
		text.Append(Format("CDF {}", document.FormatVersion).View());

		if (!document.TypeVersions.IsEmpty())
		{
			text.Append(StringView(" { "));

			for (size_t index = 0; index < document.TypeVersions.Size(); ++index)
			{
				if (index > 0)
				{
					text.Append(StringView(", "));
				}

				const CDFTypeVersion& type_version = document.TypeVersions[index];
				text.Append(Format("{} = {}", type_version.TypeName, type_version.Version).View());
			}

			text.Append(StringView(" }"));
		}

		text.Append(StringView("\n\n"));
	}

	for (const CDFMember& member : document.Root.Members)
	{
		if (!member.Name.IsEmpty())
		{
			AppendMemberName(member.Name.View(), text);
			text.Append(StringView(" = "));
		}

		WriteCDFNode(*member.pValue, 0, text);
		text.Append(StringView("\n"));
	}

	return text;
}

String FormatCDFFloat(float32 value)
{
	return FormatFloat(value);
}

String FormatCDFFloat(float64 value)
{
	return FormatFloat(value);
}

} // namespace CR
