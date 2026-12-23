// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Pancake/PancakeDocument.hpp>

#include <Core/IO/Path.hpp>

namespace CR::PancakeDetail {

Result<CDFDocument> ReadObjectDocument(StringView text, StringView file_name, StringView object_name)
{
	ErrorList errors;
	CDFDocument document = ReadCDFDocument(text, file_name, errors);

	if (errors.HasErrors())
	{
		return Error(String(errors.ToString().View().Trimmed()));
	}

	if (document.Root.Members.IsEmpty())
	{
		return CR_MAKE_ERROR("{}: error: there is no {} {{ }} object", file_name, object_name);
	}

	const CDFMember& top = document.Root.Members[0];
	const CDFNode& object = GetDocumentObject(document);

	if (document.Root.Members.Size() != 1 || !top.Name.IsEmpty() || !object.IsTypedObject() || object.Text != object_name)
	{
		return MakeLocatedError(top.Location, "The file holds one {} {{ }} object and nothing else", object_name);
	}

	return document;
}

const CDFNode& GetDocumentObject(const CDFDocument& document)
{
	return document.Root.Members[0].pValue->Resolve();
}

Result<String> ReadText(const CDFMember& member)
{
	const CDFNode& value = member.pValue->Resolve();

	if (value.Type != ECDFNodeType::String)
	{
		return MakeLocatedError(member.Location, "{} must be a string", member.Name);
	}

	return value.Text;
}

Result<uint64> ReadNumber(const CDFMember& member)
{
	const CDFNode& value = member.pValue->Resolve();
	int64 number = 0;

	if (value.Type != ECDFNodeType::Integer || !value.TryReadNumber(number) || number < 0)
	{
		return MakeLocatedError(member.Location, "{} must be a whole number from 0", member.Name);
	}

	return static_cast<uint64>(number);
}

Result<Array<String>> ReadTextList(const CDFMember& member)
{
	const CDFNode& value = member.pValue->Resolve();

	if (value.Type != ECDFNodeType::Array)
	{
		return MakeLocatedError(member.Location, "{} must be a list of strings", member.Name);
	}

	Array<String> texts;
	texts.Reserve(value.Elements.Size());

	for (const UniquePtr<CDFNode>& element : value.Elements)
	{
		const CDFNode& text = element->Resolve();

		if (text.Type != ECDFNodeType::String)
		{
			return MakeLocatedError(element->Location, "Each entry of {} must be a string", member.Name);
		}

		texts.PushBack(text.Text);
	}

	return texts;
}

Result<String> ReadRelativePath(const CDFMember& member)
{
	CR_TRY_ASSIGN(const String text, ReadText(member));
	Result<String> path = NormalizeRelativePath(text.View());

	if (!path)
	{
		return MakeLocatedError(member.Location, "{} is refused: {}", member.Name, path.error().Message());
	}

	return path;
}

} // namespace CR::PancakeDetail
