// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/CDF/CDFDocument.hpp>

#include <algorithm>
#include <limits>

namespace CR {

namespace {

constexpr int32 kMaxDepth = 64;
constexpr size_t kMaxResolveDepth = 1024;

bool IsLiteralIdent(const Token& token, StringView& out_text, ECDFNodeType& out_type)
{
	if (token.IsIdent("true") || token.IsIdent("false"))
	{
		out_type = ECDFNodeType::Bool;
		out_text = token.Value.View();
		return true;
	}

	if (token.IsIdent("True") || token.IsIdent("False"))
	{
		out_type = ECDFNodeType::Bool;
		out_text = token.IsIdent("True") ? StringView("true") : StringView("false");
		return true;
	}

	if (token.IsIdent("null"))
	{
		out_type = ECDFNodeType::Null;
		out_text = StringView("null");
		return true;
	}

	return false;
}

bool Negate(CDFNode& value)
{
	if (value.Type == ECDFNodeType::Tuple && value.Elements.Size() == 1)
	{
		CDFNode element = std::move(*value.Elements[0]);
		value = std::move(element);

		return Negate(value);
	}

	const bool named_float = value.Text.View() == StringView("inf") || value.Text.View() == StringView("nan");

	if (value.Type == ECDFNodeType::Ident && named_float)
	{
		value.Type = ECDFNodeType::Float;
	}

	if (value.Type != ECDFNodeType::Integer &&
	    value.Type != ECDFNodeType::Float &&
	    value.Type != ECDFNodeType::Reference)
	{
		return false;
	}

	if (value.Text.View().StartsWith(StringView("-")))
	{
		value.Text = value.Text.View().Substring(1);
	}
	else
	{
		String text("-");
		text.Append(value.Text.View());
		value.Text = std::move(text);
	}

	return true;
}

size_t CountNodes(const CDFNode& node, size_t limit)
{
	size_t count = 1;

	if (node.pResolved != nullptr)
	{
		count += CountNodes(*node.pResolved, limit - std::min(count, limit));
	}

	for (const UniquePtr<CDFNode>& element : node.Elements)
	{
		if (count > limit)
		{
			return count;
		}

		count += CountNodes(*element, limit - count);
	}

	for (const CDFMember& member : node.Members)
	{
		if (count > limit)
		{
			return count;
		}

		count += CountNodes(*member.pValue, limit - count);
	}

	return count;
}

bool ResolveNegated(CDFNode& reference, const CDFNode& value)
{
	CDFNode negated(value);
	negated.Location = reference.Location;

	if (!Negate(negated) || negated.Type == ECDFNodeType::Reference)
	{
		return false;
	}

	reference.pResolved = MakeUnique<CDFNode>(std::move(negated));

	return true;
}

StringView PathOf(const CDFNode& reference)
{
	const StringView text = reference.Text.View();

	if (text.StartsWith(StringView("-")))
	{
		return text.Substring(1);
	}

	return text;
}

StringView NextPathPart(StringView path, size_t& position)
{
	if (path[position] == '.')
	{
		++position;
	}

	size_t end = position;

	if (position < path.Size() && path[position] == '[')
	{
		++position;
		end = position;

		while (end < path.Size() && path[end] != ']')
		{
			++end;
		}
	}
	else
	{
		while (end < path.Size() && path[end] != '.' && path[end] != '[')
		{
			++end;
		}
	}

	const StringView part = path.Substring(position, end - position);
	position = end < path.Size() && path[end] == ']' ? end + 1 : end;

	return part;
}

const CDFNode* FindPathPart(const CDFNode& current, StringView part, bool top_level)
{
	uint32 index = 0;
	const bool is_list = current.Type == ECDFNodeType::Array || current.Type == ECDFNodeType::Tuple;

	if (!top_level && is_list && ParseNumberText(part, index))
	{
		if (index >= current.Elements.Size())
		{
			return nullptr;
		}

		return current.Elements[index].Get();
	}

	if (const CDFNode* member = current.GetMember(part))
	{
		return member;
	}

	if (!top_level)
	{
		return nullptr;
	}

	for (const CDFMember& member : current.Members)
	{
		const CDFNode& value = *member.pValue;

		if (member.Name.IsEmpty() && value.Header.HasValue() && value.Header->Value.View() == part)
		{
			return &value;
		}
	}

	return nullptr;
}

} // namespace

ReferenceResolver::ReferenceResolver(CDFNode& root, ErrorList& error_list) : mRoot(root), mErrorList(error_list) {}

ReferenceResolver::ReferenceResolver(CDFNode& upgraded_root, const CDFDocument& document, ErrorList& error_list)
	: mRoot(upgraded_root),
	  mpWrittenRoot(&document.Root),
	  mErrorList(error_list),
	  mLevel(EErrorLevel::Warning),
	  mCopiedNodes(document.CopiedNodes)
{
}

bool ReferenceResolver::ResolveChildren(CDFNode& node)
{
	bool resolved = true;

	for (UniquePtr<CDFNode>& element : node.Elements)
	{
		resolved &= ResolveNode(*element);
	}

	for (CDFMember& member : node.Members)
	{
		resolved &= ResolveNode(*member.pValue);
	}

	return resolved;
}

void ReferenceResolver::ResolveReferencesInUpgradedObjects(CDFNode& node)
{
	UnresolveReferencesInUpgradedObjects(node, false);
	mNamesUpgraded.Clear();

	for (CDFNode* reference : mPendingOrder)
	{
		(void)ResolveNode(*reference);
	}

	mPendingOrder.Clear();
	mPending.Clear();
	mFailed.Clear();
}

bool ReferenceResolver::ResolveNode(CDFNode& node)
{
	if (mFailed.Contains(&node))
	{
		return false;
	}

	const bool unresolved = node.Type == ECDFNodeType::Reference && node.pResolved == nullptr;

	if (unresolved && mpWrittenRoot != nullptr && !mPending.Contains(&node))
	{
		MarkFailed(node);
		return false;
	}

	if (mResolving.Contains(&node))
	{
		Report(node.Location, "Reference {} is part of a cycle", node.Text.View());
		return false;
	}

	if (mResolving.Size() >= kMaxResolveDepth)
	{
		Report(node.Location, "References chain more than {} deep", kMaxResolveDepth);
		MarkFailed(node);
		return false;
	}

	mResolving.PushBack(&node);
	bool resolved = true;

	if (unresolved)
	{
		resolved = ResolveReference(node);
	}
	else
	{
		resolved = ResolveChildren(node);
	}

	mResolving.PopBack();

	return resolved;
}

bool ReferenceResolver::ResolveReference(CDFNode& node)
{
	const bool negated = node.Text.View().StartsWith(StringView("-"));
	const StringView path = PathOf(node);
	CDFNode* target = nullptr;

	if (!WalkPath(path, target))
	{
		MarkFailed(node);
		return false;
	}

	if (target != nullptr && mResolving.Contains(target))
	{
		Report(node.Location, "Reference {} is part of a cycle", node.Text.View());
		MarkFailed(node);
		return false;
	}

	if (target != nullptr && !ResolveNode(*target))
	{
		MarkFailed(node);
		return false;
	}

	const CDFNode* found = target;

	if (found == nullptr && mpWrittenRoot != nullptr)
	{
		found = FindPathInOriginalDocument(path);

		if (found != nullptr)
		{
			mErrorList.AddWarning(
				node.Location,
				"Reference {} names nothing after the upgrade, so it reads the value the file wrote",
				node.Text.View());
		}
	}

	if (found == nullptr)
	{
		Report(node.Location, "Reference {} names nothing", node.Text.View());
	}
	else if (!negated)
	{
		return CopyReferencedValue(node, *found);
	}
	else if (ResolveNegated(node, found->Resolve()))
	{
		return true;
	}
	else
	{
		Report(node.Location, "Reference {} negates a value that isn't a number", node.Text.View());
	}

	MarkFailed(node);

	return false;
}

bool ReferenceResolver::CopyReferencedValue(CDFNode& reference, const CDFNode& target)
{
	const size_t remaining = kMaxCopiedNodes - std::min(mCopiedNodes, kMaxCopiedNodes);
	const size_t size = CountNodes(target, remaining);

	if (size <= remaining)
	{
		mCopiedNodes += size;
		reference.pResolved = MakeUnique<CDFNode>(target);
		return true;
	}

	mErrorList.AddError(
		reference.Location,
		"Reference {} would copy more than {} values in all, so it is left unresolved",
		reference.Text.View(),
		kMaxCopiedNodes);
	MarkFailed(reference);

	return false;
}

void ReferenceResolver::UnresolveReferencesInUpgradedObjects(CDFNode& node, bool upgraded)
{
	upgraded |= node.bUpgraded;

	if (node.Type == ECDFNodeType::Reference && !node.bFailed && (upgraded || NamesUpgraded(node)))
	{
		DropCopy(node);
		return;
	}

	if (node.pResolved != nullptr)
	{
		UnresolveReferencesInUpgradedObjects(*node.pResolved, upgraded);
	}

	for (UniquePtr<CDFNode>& element : node.Elements)
	{
		UnresolveReferencesInUpgradedObjects(*element, upgraded);
	}

	for (CDFMember& member : node.Members)
	{
		UnresolveReferencesInUpgradedObjects(*member.pValue, upgraded);
	}
}

void ReferenceResolver::DropCopy(CDFNode& reference)
{
	if (reference.pResolved != nullptr)
	{
		const size_t size = CountNodes(*reference.pResolved, std::numeric_limits<size_t>::max());
		mCopiedNodes -= std::min(size, mCopiedNodes);
		reference.pResolved.Reset();
	}

	if (mPending.Insert(&reference))
	{
		mPendingOrder.PushBack(&reference);
	}
}

bool ReferenceResolver::NamesUpgraded(const CDFNode& reference)
{
	if (const auto found = mNamesUpgraded.Find(&reference); found != mNamesUpgraded.end())
	{
		return found->Value;
	}

	const bool names_upgraded = FindNamesUpgraded(reference);
	mNamesUpgraded.Insert(&reference, names_upgraded);

	return names_upgraded;
}

bool ReferenceResolver::FindNamesUpgraded(const CDFNode& reference)
{
	if (reference.pResolved == nullptr)
	{
		return false;
	}

	const StringView path = PathOf(reference);
	size_t position = path.Size() > 0 && path[0] == '$' ? 1 : 0;
	const CDFNode* node = &mRoot;
	bool top_level = true;

	while (true)
	{
		bool changed = false;
		const CDFNode* value = FollowUnchanged(*node, changed);

		if (changed || value == nullptr || position >= path.Size())
		{
			return changed;
		}

		node = FindPathPart(*value, NextPathPart(path, position), top_level);
		top_level = false;

		if (node == nullptr)
		{
			return false;
		}
	}
}

const CDFNode* ReferenceResolver::FollowUnchanged(const CDFNode& node, bool& out_changed)
{
	const CDFNode* value = &node;

	while (value->Type == ECDFNodeType::Reference)
	{
		if (mPending.Contains(value) || NamesUpgraded(*value))
		{
			out_changed = true;
			return nullptr;
		}

		if (value->pResolved == nullptr)
		{
			return nullptr;
		}

		value = value->pResolved.Get();
	}

	out_changed = value->bUpgraded;

	return value;
}

void ReferenceResolver::MarkFailed(CDFNode& reference)
{
	mFailed.Insert(&reference);
	reference.bFailed = true;
}

bool ReferenceResolver::WalkPath(StringView path, CDFNode*& out_target)
{
	CDFNode* node = &mRoot;
	size_t position = path.Size() > 0 && path[0] == '$' ? 1 : 0;
	bool top_level = true;
	out_target = nullptr;

	while (position < path.Size())
	{
		const StringView part = NextPathPart(path, position);

		if (node->Type == ECDFNodeType::Reference && !ResolveNode(*node))
		{
			return false;
		}

		node = const_cast<CDFNode*>(FindPathPart(node->Resolve(), part, top_level));

		if (node == nullptr)
		{
			return true;
		}

		top_level = false;
	}

	out_target = node;

	return true;
}

const CDFNode* ReferenceResolver::FindPathInOriginalDocument(StringView path) const
{
	const CDFNode* node = mpWrittenRoot;
	size_t position = path.Size() > 0 && path[0] == '$' ? 1 : 0;
	bool top_level = true;

	while (node != nullptr && position < path.Size())
	{
		const StringView part = NextPathPart(path, position);
		const CDFNode& current = node->Resolve();

		if (current.Type == ECDFNodeType::Reference)
		{
			return nullptr;
		}

		node = FindPathPart(current, part, top_level);
		top_level = false;
	}

	if (node == nullptr || node->Resolve().Type == ECDFNodeType::Reference)
	{
		return nullptr;
	}

	return node;
}

uint32 CDFDocument::GetTypeVersion(StringView type_name) const
{
	for (const CDFTypeVersion& type_version : TypeVersions)
	{
		if (type_version.TypeName.View() == type_name)
		{
			return type_version.Version;
		}
	}

	return 0;
}

CDFNode* CDFDocument::GetFirstObject()
{
	for (CDFMember& member : Root.Members)
	{
		if (member.pValue->IsTypedObject())
		{
			return member.pValue.Get();
		}
	}

	return nullptr;
}

void DocumentReader::ReadDocument(CDFDocument& out_document)
{
	mpDocument = &out_document;
	out_document.Root.Type = ECDFNodeType::Object;
	ReadBody(out_document.Root, true);
	mpDocument = nullptr;
}

bool DocumentReader::IsHeaderStart() const
{
	return mTokenStream.IsFileStart() &&
	       mTokenStream.Peek().IsIdent("CDF") &&
	       mTokenStream.Peek(1).Is(ETokenClass::Integer);
}

void DocumentReader::ReadHeader()
{
	const Token& cdf = mTokenStream.Next();
	uint32 format_version = 0;

	const bool read = ReadVersion(mTokenStream.Next(), format_version);

	if (read && mpDocument->FormatVersion == 0)
	{
		mpDocument->FormatVersion = format_version;
	}
	else if (read && mpDocument->FormatVersion != format_version)
	{
		mErrorList.AddError(
			cdf.Location,
			"The header gives format version {}, but an earlier header gives {}",
			format_version,
			mpDocument->FormatVersion);
	}

	if (!mTokenStream.Peek().Is(ETokenClass::OpenBrace))
	{
		return;
	}

	mTokenStream.Next();

	while (mTokenStream.HasNext() && !mTokenStream.Peek().Is(ETokenClass::CloseBrace))
	{
		if (mTokenStream.Peek().Is(ETokenClass::Comma))
		{
			mTokenStream.Next();
			continue;
		}

		const Token& name = mTokenStream.Next();

		if (!name.Is(ETokenClass::Ident) ||
		    !Expect(ETokenClass::Equals, "'=' after a type in the header") ||
		    !mTokenStream.Peek().Is(ETokenClass::Integer))
		{
			mErrorList.AddError(name.Location, "The header lists a type as `Type = version`");
			SkipToNextEntry();
			continue;
		}

		uint32 version = 0;

		if (ReadVersion(mTokenStream.Next(), version))
		{
			MergeTypeVersion(name, version);
		}
	}

	Expect(ETokenClass::CloseBrace, "'}' to end the header");
}

bool DocumentReader::ReadVersion(const Token& token, uint32& out_version)
{
	if (ParseNumberText(token.Value.View(), out_version))
	{
		return true;
	}

	mErrorList.AddError(
		token.Location,
		"{} isn't a version, which is a whole number from 0 to {}",
		token.Value.View(),
		std::numeric_limits<uint32>::max());

	return false;
}

void DocumentReader::MergeTypeVersion(const Token& name, uint32 version)
{
	for (const CDFTypeVersion& type_version : mpDocument->TypeVersions)
	{
		if (type_version.TypeName == name.Value)
		{
			if (type_version.Version != version)
			{
				mErrorList.AddError(
					name.Location,
					"The header gives {} version {}, but an earlier header gives {}",
					name.Value.View(),
					version,
					type_version.Version);
			}

			return;
		}
	}

	mpDocument->TypeVersions.PushBack(CDFTypeVersion{name.Value, version});
}

void DocumentReader::ReadBody(CDFNode& object, bool top_level)
{
	const bool was_in_list = mbInList;
	mbInList = false;

	while (mTokenStream.HasNext())
	{
		const Token& token = mTokenStream.Peek();

		if (token.Is(ETokenClass::CloseBrace) && !top_level)
		{
			mbInList = was_in_list;
			return;
		}

		if (token.Is(ETokenClass::Comma) || token.Is(ETokenClass::Semicolon))
		{
			mTokenStream.Next();
			continue;
		}

		if (IsHeaderStart())
		{
			ReadHeader();
			continue;
		}

		const size_t start = mTokenStream.GetPosition();

		if (top_level && IsTypedObjectStart())
		{
			CDFNode value;

			if (ReadTypedObject(value))
			{
				object.Members.PushBack(CDFMember{String(), MakeUnique<CDFNode>(std::move(value)), token.Location});
				continue;
			}
		}
		else if (ReadEntry(object))
		{
			continue;
		}

		SkipToNextEntry();

		if (mTokenStream.GetPosition() == start)
		{
			mTokenStream.Next();
		}
	}

	if (!top_level)
	{
		mErrorList.AddError(object.Location, "An object is never closed with '}}'");
	}

	mbInList = was_in_list;
}

bool DocumentReader::ReadEntry(CDFNode& object)
{
	const Token& name = mTokenStream.Peek();

	if (!name.Is(ETokenClass::Ident) && !name.Is(ETokenClass::String) && !name.Is(ETokenClass::Integer))
	{
		mErrorList.AddError(name.Location, "Expected a field name");
		return false;
	}

	mTokenStream.Next();

	if (!Expect(ETokenClass::Equals, "'=' after a field name"))
	{
		return false;
	}

	CDFNode value;

	if (!ReadValue(value))
	{
		return false;
	}

	object.Members.PushBack(CDFMember{name.Value, MakeUnique<CDFNode>(std::move(value)), name.Location});

	return true;
}

bool DocumentReader::EnterNesting()
{
	if (mDepth >= kMaxDepth)
	{
		mErrorList.AddError(mTokenStream.Peek().Location, "Values nest more than {} deep", kMaxDepth);
		return false;
	}

	++mDepth;

	return true;
}

bool DocumentReader::ReadValue(CDFNode& out_value)
{
	if (!EnterNesting())
	{
		return false;
	}

	const bool read = ReadExpression(out_value);
	--mDepth;

	return read;
}

bool DocumentReader::ReadExpression(CDFNode& out_value)
{
	const SourceLocation location = mTokenStream.Peek().Location;
	CDFNode first;

	if (!ReadTerm(first))
	{
		return false;
	}

	if (!mTokenStream.Peek().Is(ETokenClass::Pipe))
	{
		out_value = std::move(first);
		return true;
	}

	out_value.Type = ECDFNodeType::Expression;
	out_value.Location = location;
	out_value.AddElement(std::move(first));

	while (mTokenStream.Peek().Is(ETokenClass::Pipe))
	{
		mTokenStream.Next();
		CDFNode operand;

		if (!ReadTerm(operand))
		{
			return false;
		}

		out_value.AddElement(std::move(operand));
	}

	return true;
}

bool DocumentReader::ReadTerm(CDFNode& out_value)
{
	const Token& token = mTokenStream.Peek();
	out_value.Location = token.Location;

	if (IsEntryStart())
	{
		mErrorList.AddError(mTokenStream.Previous().Location, "Expected a value");
		return false;
	}

	StringView literal_text;
	ECDFNodeType literal_type = ECDFNodeType::None;

	switch (token.Class)
	{
	case ETokenClass::Integer:
		out_value.Type = ECDFNodeType::Integer;
		out_value.Text = mTokenStream.Next().Value;
		return true;
	case ETokenClass::Float:
		out_value.Type = ECDFNodeType::Float;
		out_value.Text = mTokenStream.Next().Value;
		return true;
	case ETokenClass::String:
		out_value.Type = ECDFNodeType::String;
		out_value.Text = mTokenStream.Next().Value;
		return true;
	case ETokenClass::Minus:
		return ReadNegated(out_value);
	case ETokenClass::OpenParenth:
		return ReadList(out_value, ETokenClass::CloseParenth, ECDFNodeType::Tuple);
	case ETokenClass::OpenBracket:
		return ReadList(out_value, ETokenClass::CloseBracket, ECDFNodeType::Array);
	case ETokenClass::OpenBrace:
		mTokenStream.Next();
		out_value.Type = ECDFNodeType::Object;
		ReadBody(out_value, false);

		return Expect(ETokenClass::CloseBrace, "'}' to close an object");
	case ETokenClass::Ident:
		if (token.Value.View().StartsWith(StringView("$")))
		{
			return ReadReference(out_value);
		}

		if (IsLiteralIdent(token, literal_text, literal_type))
		{
			mTokenStream.Next();
			out_value.Type = literal_type;
			out_value.Text = literal_text;
			return true;
		}

		if (IsTypedObjectStart())
		{
			return ReadTypedObject(out_value);
		}

		if (mTokenStream.Peek(1).Is(ETokenClass::OpenParenth) &&
		    (!mbInList || mTokenStream.Peek(1).Location.Line == token.Location.Line))
		{
			out_value.Text = mTokenStream.Next().Value;

			if (!ReadList(out_value, ETokenClass::CloseParenth, ECDFNodeType::Tuple))
			{
				return false;
			}

			out_value.Type = ECDFNodeType::Call;
			return true;
		}

		out_value.Type = ECDFNodeType::Ident;
		out_value.Text = mTokenStream.Next().Value;

		return true;
	default:
		mErrorList.AddError(token.Location, "Expected a value");
		return false;
	}
}

bool DocumentReader::ReadNegated(CDFNode& out_value)
{
	const SourceLocation location = mTokenStream.Next().Location;

	if (!EnterNesting())
	{
		return false;
	}

	const bool read = ReadTerm(out_value);
	--mDepth;

	if (!read)
	{
		return false;
	}

	if (!Negate(out_value))
	{
		mErrorList.AddError(location, "A minus can only come before a number or a reference");
		return false;
	}

	out_value.Location = location;

	return true;
}

bool DocumentReader::ReadTypedObject(CDFNode& out_value)
{
	const Token& class_name = mTokenStream.Next();
	out_value.Type = ECDFNodeType::Object;
	out_value.Text = class_name.Value;
	out_value.Location = class_name.Location;

	if (!mTokenStream.Peek().Is(ETokenClass::OpenBrace))
	{
		out_value.Header = mTokenStream.Next();
	}

	if (!Expect(ETokenClass::OpenBrace, "'{' to open an object"))
	{
		return false;
	}

	ReadBody(out_value, false);

	return Expect(ETokenClass::CloseBrace, "'}' to close an object");
}

bool DocumentReader::ReadList(CDFNode& out_value, ETokenClass close, ECDFNodeType type)
{
	mTokenStream.Next();
	out_value.Type = type;
	const bool was_in_list = mbInList;
	mbInList = true;

	while (true)
	{
		const Token& token = mTokenStream.Peek();

		if (token.Is(close))
		{
			mTokenStream.Next();
			mbInList = was_in_list;

			return true;
		}

		if (token.Is(ETokenClass::Empty))
		{
			mErrorList.AddError(out_value.Location, "A list is never closed");
			mbInList = was_in_list;

			return false;
		}

		if (token.Is(ETokenClass::Comma))
		{
			mTokenStream.Next();
			continue;
		}

		CDFNode element;

		if (!ReadValue(element))
		{
			mbInList = was_in_list;

			return false;
		}

		out_value.AddElement(std::move(element));
	}
}

bool DocumentReader::ReadReference(CDFNode& out_value)
{
	out_value.Type = ECDFNodeType::Reference;
	const Token& name = mTokenStream.Next();
	out_value.Text = name.Value;
	const int32 line = name.Location.Line;

	while (true)
	{
		const Token& token = mTokenStream.Peek();

		if (mbInList && token.Location.Line != line)
		{
			return true;
		}

		if (token.Is(ETokenClass::Dot) &&
		    (mTokenStream.Peek(1).Is(ETokenClass::Ident) || mTokenStream.Peek(1).Is(ETokenClass::Integer)))
		{
			mTokenStream.Next();
			out_value.Text.Append(StringView("."));
			out_value.Text.Append(mTokenStream.Next().Value.View());
		}
		else if (
			token.Is(ETokenClass::OpenBracket) &&
			mTokenStream.Peek(1).Is(ETokenClass::Integer) &&
			mTokenStream.Peek(2).Is(ETokenClass::CloseBracket))
		{
			mTokenStream.Next();
			out_value.Text.Append(StringView("["));
			out_value.Text.Append(mTokenStream.Next().Value.View());
			out_value.Text.Append(StringView("]"));
			mTokenStream.Next();
		}
		else
		{
			return true;
		}
	}
}

bool DocumentReader::IsTypedObjectStart() const
{
	const Token& first = mTokenStream.Peek();

	if (!first.Is(ETokenClass::Ident) || first.Value.View().StartsWith(StringView("$")))
	{
		return false;
	}

	const Token& second = mTokenStream.Peek(1);

	if (mbInList && second.Location.Line != first.Location.Line)
	{
		return false;
	}

	if (second.Is(ETokenClass::OpenBrace))
	{
		return true;
	}

	const bool header = second.Is(ETokenClass::String) ||
	                    second.Is(ETokenClass::Integer) ||
	                    second.Is(ETokenClass::Ident);
	const Token& brace = mTokenStream.Peek(2);

	return header && brace.Is(ETokenClass::OpenBrace) && (!mbInList || brace.Location.Line == first.Location.Line);
}

bool DocumentReader::IsEntryStart() const
{
	const Token& name = mTokenStream.Peek();
	const bool named = name.Is(ETokenClass::Ident) || name.Is(ETokenClass::String) || name.Is(ETokenClass::Integer);

	return named && mTokenStream.Peek(1).Is(ETokenClass::Equals);
}

void DocumentReader::SkipToNextEntry()
{
	int32 depth = 0;

	while (mTokenStream.HasNext())
	{
		const Token& token = mTokenStream.Peek();

		if (depth == 0 && (IsEntryStart() || token.Is(ETokenClass::CloseBrace)))
		{
			return;
		}

		if (token.Is(ETokenClass::OpenBrace) ||
		    token.Is(ETokenClass::OpenBracket) ||
		    token.Is(ETokenClass::OpenParenth))
		{
			++depth;
		}
		else if (
			depth > 0 && (token.Is(ETokenClass::CloseBrace) ||
			              token.Is(ETokenClass::CloseBracket) ||
			              token.Is(ETokenClass::CloseParenth)))
		{
			--depth;
		}

		mTokenStream.Next();
	}
}

bool DocumentReader::Expect(ETokenClass token_class, StringView what)
{
	const Token& token = mTokenStream.Peek();

	if (!token.Is(token_class))
	{
		mErrorList.AddError(token.Location, "Expected {}", what);
		return false;
	}

	mTokenStream.Next();

	return true;
}

void ResolveReferences(CDFDocument& document, ErrorList& error_list)
{
	ReferenceResolver resolver(document.Root, error_list);
	(void)resolver.ResolveChildren(document.Root);
	document.CopiedNodes = resolver.GetCopiedNodes();
}

CDFDocument
ReadCDFDocument(StringView source, StringView file_name, ErrorList& error_list, CDFIncludeLoader include_loader)
{
	CDFDocument document;
	Lexer(document.Tokens, error_list, include_loader).Analyze(source, file_name);
	DocumentReader(document.Tokens, error_list).ReadDocument(document);
	ResolveReferences(document, error_list);

	return document;
}

} // namespace CR
