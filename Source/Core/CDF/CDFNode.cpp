// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/CDF/CDFNode.hpp>

#include <Core/Hash.hpp>
#include <Core/Logging/LogChannels.hpp>

namespace CR {

namespace {

constexpr size_t kMinIndexedMembers = 16;

uint64 HashMemberName(StringView name)
{
	return HashChars(name);
}

} // namespace

CDFNode::CDFNode(const CDFNode& other)
	: Type(other.Type),
	  Text(other.Text),
	  Header(other.Header),
	  Location(other.Location),
	  bUpgraded(other.bUpgraded),
	  bFailed(other.bFailed)
{
	if (other.pResolved != nullptr)
	{
		pResolved = MakeUnique<CDFNode>(*other.pResolved);
	}

	for (const UniquePtr<CDFNode>& element : other.Elements)
	{
		Elements.PushBack(MakeUnique<CDFNode>(*element));
	}

	for (const CDFMember& member : other.Members)
	{
		Members.PushBack(CDFMember{member.Name, MakeUnique<CDFNode>(*member.pValue), member.Location});
	}
}

CDFNode& CDFNode::operator=(const CDFNode& other)
{
	if (this != &other)
	{
		CDFNode copy(other);
		*this = std::move(copy);
	}

	return *this;
}

CDFNode::~CDFNode() = default;

const CDFNode& CDFNode::Resolve() const
{
	const CDFNode* node = this;

	while (node->Type == ECDFNodeType::Reference && node->pResolved != nullptr)
	{
		node = node->pResolved.Get();
	}

	return *node;
}

CDFNode& CDFNode::Resolve()
{
	CDFNode* node = this;

	while (node->Type == ECDFNodeType::Reference && node->pResolved != nullptr)
	{
		node = node->pResolved.Get();
	}

	return *node;
}

void CDFNode::UpdateMemberIndex() const
{
	if (mpIndexedMembers != Members.Data() || mNumIndexedMembers > Members.Size())
	{
		mMemberIndex.Clear();
		mNumIndexedMembers = 0;
		mpIndexedMembers = Members.Data();
	}

	for (; mNumIndexedMembers < Members.Size(); ++mNumIndexedMembers)
	{
		(void)mMemberIndex.Insert(HashMemberName(Members[mNumIndexedMembers].Name.View()), uint32(mNumIndexedMembers));
	}
}

size_t CDFNode::FindMemberIndex(StringView name) const
{
	if (Members.Size() >= kMinIndexedMembers)
	{
		UpdateMemberIndex();
		const auto found = mMemberIndex.Find(HashMemberName(name));

		if (found == mMemberIndex.end())
		{
			return Members.Size();
		}

		if (found->Value < Members.Size() && Members[found->Value].Name.View() == name)
		{
			return found->Value;
		}
	}

	for (size_t index = 0; index < Members.Size(); ++index)
	{
		if (Members[index].Name.View() == name)
		{
			return index;
		}
	}

	return Members.Size();
}

CDFNode* CDFNode::GetMember(StringView name)
{
	const size_t index = FindMemberIndex(name);

	if (index == Members.Size())
	{
		return nullptr;
	}

	return Members[index].pValue.Get();
}

const CDFNode* CDFNode::GetMember(StringView name) const
{
	return const_cast<CDFNode*>(this)->GetMember(name);
}

CDFNode& CDFNode::SetMember(StringView name, CDFNode&& value)
{
	if (CDFNode* existing = GetMember(name))
	{
		CDFNode replacement = std::move(value);
		*existing = std::move(replacement);

		return *existing;
	}

	Members.PushBack(CDFMember{name, MakeUnique<CDFNode>(std::move(value)), Location});

	return *Members.Back().pValue;
}

bool CDFNode::RemoveMember(StringView name)
{
	const size_t index = FindMemberIndex(name);

	if (index == Members.Size())
	{
		return false;
	}

	Members.EraseAt(index);
	mpIndexedMembers = nullptr;

	return true;
}

bool CDFNode::RenameMember(StringView name, StringView new_name)
{
	for (CDFMember& member : Members)
	{
		if (member.Name.View() == name)
		{
			member.Name = new_name;
			mpIndexedMembers = nullptr;

			return true;
		}
	}

	return false;
}

CDFNode& CDFNode::AddElement(CDFNode&& element)
{
	Elements.PushBack(MakeUnique<CDFNode>(std::move(element)));
	return *Elements.Back();
}

CDFNode CDFNode::MakeLiteral(ECDFNodeType type, StringView text)
{
	CDFNode node;
	node.Type = type;
	node.Text = text;

	return node;
}

bool CDFNode::ReadClampedInteger(int64 min, uint64 max, uint64& out_bits, bool& out_clamped) const
{
	const CDFNode& value = Resolve();

	if (value.Type == ECDFNodeType::Integer || value.Type == ECDFNodeType::Float)
	{
		const bool is_float = value.Type == ECDFNodeType::Float;
		return ParseClampedInteger(value.Text.View(), is_float, min, max, out_bits, out_clamped);
	}

	const bool combines = value.Type == ECDFNodeType::Expression ||
	                      (value.Type == ECDFNodeType::Tuple && value.Elements.Size() == 1);

	if (!combines)
	{
		return false;
	}

	out_bits = 0;

	for (const UniquePtr<CDFNode>& operand : value.Elements)
	{
		uint64 part = 0;

		if (!operand->ReadClampedInteger(min, max, part, out_clamped))
		{
			return false;
		}

		out_bits |= part;
	}

	return true;
}

void CDFNode::WarnClamped() const
{
	gLogConfig.Warning(
		"{}:{}:{}: The value is out of range for the type it is read as, so it is clamped",
		Location.GetFileName(),
		Location.Line,
		Location.Column);
}

} // namespace CR
