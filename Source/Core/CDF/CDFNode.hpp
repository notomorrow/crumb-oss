// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/CDF/Token.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/TextParsing.hpp>
#include <Core/Utilities/Optional.hpp>

#include <limits>
#include <type_traits>

namespace CR {

CR_DECLARE_ENUM_TYPED(
	ECDFNodeType,
	uint8,
	None,
	Null,
	Bool,
	Integer,
	Float,
	String,
	Ident,
	Tuple,
	Array,
	Object,
	Call,
	Reference,
	Expression);

struct CDFNode;

CR_FORCEINLINE bool IsCDFSectionName(StringView name)
{
	return name.StartsWith(StringView("$"));
}

struct CDFMember
{
	String Name;
	UniquePtr<CDFNode> pValue;
	SourceLocation Location;
};

struct CDFNode
{
	ECDFNodeType Type = ECDFNodeType::None;

	String Text;

	Optional<Token> Header;

	Array<UniquePtr<CDFNode>> Elements;
	Array<CDFMember> Members;

	UniquePtr<CDFNode> pResolved;

	SourceLocation Location;

	bool bUpgraded = false;

	bool bFailed = false;

	CDFNode() = default;
	CDFNode(const CDFNode& other);
	CDFNode& operator=(const CDFNode& other);
	CDFNode(CDFNode&& other) noexcept = default;
	CDFNode& operator=(CDFNode&& other) noexcept = default;
	~CDFNode();

	CR_FORCEINLINE bool IsTypedObject() const
	{
		return Type == ECDFNodeType::Object && !Text.IsEmpty();
	}

	const CDFNode& Resolve() const;
	CDFNode& Resolve();

	CDFNode* GetMember(StringView name);
	const CDFNode* GetMember(StringView name) const;

	CDFNode& SetMember(StringView name, CDFNode&& value);

	bool RemoveMember(StringView name);

	bool RenameMember(StringView name, StringView new_name);

	CDFNode& AddElement(CDFNode&& element);

	template <typename T>
	T GetMemberValue(StringView name, const T& fallback) const
	{
		const CDFNode* member = GetMember(name);

		if (member == nullptr)
		{
			return fallback;
		}

		return member->Resolve().GetValue<T>(fallback);
	}

	template <typename T>
	T GetValue(const T& fallback) const;

	template <typename T>
	bool TryReadNumber(T& out_value) const;

	static CDFNode MakeLiteral(ECDFNodeType type, StringView text);

private:
	bool ReadClampedInteger(int64 min, uint64 max, uint64& out_bits, bool& out_clamped) const;

	void WarnClamped() const;

private:
	size_t FindMemberIndex(StringView name) const;

	void UpdateMemberIndex() const;

	mutable HashMap<uint64, uint32> mMemberIndex;
	mutable const CDFMember* mpIndexedMembers = nullptr;
	mutable size_t mNumIndexedMembers = 0;
};

template <typename T>
T CDFNode::GetValue(const T& fallback) const
{
	if constexpr (std::is_same_v<T, bool>)
	{
		if (Type == ECDFNodeType::Bool)
		{
			return Text.View() == StringView("true");
		}

		return fallback;
	}
	else if constexpr (std::is_arithmetic_v<T>)
	{
		T value{};

		if (!TryReadNumber(value))
		{
			return fallback;
		}

		return value;
	}
	else
	{
		if (Type != ECDFNodeType::String && Type != ECDFNodeType::Ident)
		{
			return fallback;
		}

		return T(Text.View());
	}
}

template <typename T>
bool CDFNode::TryReadNumber(T& out_value) const
{
	if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>)
	{
		uint64 bits = 0;
		bool clamped = false;
		const int64 min = static_cast<int64>(std::numeric_limits<T>::lowest());
		const uint64 max = static_cast<uint64>(std::numeric_limits<T>::max());

		if (!ReadClampedInteger(min, max, bits, clamped))
		{
			return false;
		}

		if (clamped)
		{
			WarnClamped();
		}

		out_value = static_cast<T>(bits);

		return true;
	}
	else
	{
		if (Type == ECDFNodeType::Tuple && Elements.Size() == 1)
		{
			return Elements[0]->TryReadNumber(out_value);
		}

		if (Type == ECDFNodeType::Reference)
		{
			const CDFNode& target = Resolve();
			return &target != this && target.TryReadNumber(out_value);
		}

		if (Type == ECDFNodeType::Integer)
		{
			if (ParseNumberText(Text.View(), out_value))
			{
				return true;
			}

			int64 signed_value = 0;
			uint64 unsigned_value = 0;

			if (ParseNumberText(Text.View(), signed_value))
			{
				out_value = static_cast<T>(signed_value);
				return true;
			}

			if (ParseNumberText(Text.View(), unsigned_value))
			{
				out_value = static_cast<T>(unsigned_value);
				return true;
			}

			return false;
		}

		return Type == ECDFNodeType::Float && ParseNumberText(Text.View(), out_value);
	}
}

} // namespace CR
