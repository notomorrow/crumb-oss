// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <concepts>
#include <initializer_list>

namespace CR {

class JSONValue;
class JSONObject;

using JSONArray = Array<JSONValue>;

struct JSONNull
{
};

enum class EJSONType : uint8
{
	Undefined,
	Null,
	Bool,
	Number,
	String,
	Array,
	Object
};

class JSONValue
{
public:
	JSONValue() = default;

	JSONValue(JSONNull) : mType(EJSONType::Null) {}

	JSONValue(bool value) : mType(EJSONType::Bool), mbBool(value) {}

	JSONValue(float64 value) : mType(EJSONType::Number), mNumber(value) {}

	template <typename T>
		requires(std::integral<T> && !std::same_as<T, bool>) || std::same_as<T, float32>
	JSONValue(T value) : mType(EJSONType::Number), mNumber(static_cast<float64>(value))
	{
	}

	JSONValue(StringView value) : mType(EJSONType::String), mString(value) {}

	JSONValue(const char* value) : JSONValue(StringView(value)) {}

	JSONValue(String value) : mType(EJSONType::String), mString(std::move(value)) {}

	JSONValue(JSONArray array);
	JSONValue(JSONObject object);

	JSONValue(const JSONValue& other);
	JSONValue& operator=(const JSONValue& other);
	JSONValue(JSONValue&& other) noexcept = default;
	JSONValue& operator=(JSONValue&& other) noexcept = default;
	~JSONValue();

	CR_FORCEINLINE EJSONType GetType() const
	{
		return mType;
	}

	CR_FORCEINLINE bool IsUndefined() const
	{
		return mType == EJSONType::Undefined;
	}

	CR_FORCEINLINE bool IsNull() const
	{
		return mType == EJSONType::Null;
	}

	CR_FORCEINLINE bool IsNullOrUndefined() const
	{
		return mType == EJSONType::Null || mType == EJSONType::Undefined;
	}

	CR_FORCEINLINE bool IsBool() const
	{
		return mType == EJSONType::Bool;
	}

	CR_FORCEINLINE bool IsNumber() const
	{
		return mType == EJSONType::Number;
	}

	CR_FORCEINLINE bool IsString() const
	{
		return mType == EJSONType::String;
	}

	CR_FORCEINLINE bool IsArray() const
	{
		return mType == EJSONType::Array;
	}

	CR_FORCEINLINE bool IsObject() const
	{
		return mType == EJSONType::Object;
	}

	bool AsBool() const;
	float64 AsNumber() const;
	const String& AsString() const;
	String& AsString();
	const JSONArray& AsArray() const;
	JSONArray& AsArray();
	const JSONObject& AsObject() const;
	JSONObject& AsObject();

	bool ToBool(bool default_value = false) const;

	float64 ToNumber(float64 default_value = 0.0) const;

	int32 ToInt32(int32 default_value = 0) const;
	int64 ToInt64(int64 default_value = 0) const;
	uint32 ToUInt32(uint32 default_value = 0) const;
	uint64 ToUInt64(uint64 default_value = 0) const;
	float32 ToFloat(float32 default_value = 0.0f) const;

	String ToString(bool representation = false) const;

	const JSONValue& operator[](size_t index) const;

	const JSONValue& operator[](StringView key) const;

	const JSONValue& Get(StringView path) const;

	void Set(StringView path, JSONValue value);

	bool operator==(const JSONValue& other) const;

	static const JSONValue& Undefined();

private:
	EJSONType mType = EJSONType::Undefined;
	bool mbBool = false;
	float64 mNumber = 0.0;
	String mString;
	UniquePtr<JSONArray> mpArray;
	UniquePtr<JSONObject> mpObject;
};

class JSONObject
{
public:
	struct Member
	{
		String Key;
		JSONValue Value;
	};

	using ConstMemberIterator = Array<Member>::ConstIterator;
	using MemberIterator = Array<Member>::Iterator;

public:
	JSONObject() = default;

	JSONObject(std::initializer_list<Member> members);

	CR_FORCEINLINE size_t Size() const
	{
		return mMembers.Size();
	}

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mMembers.IsEmpty();
	}

	const JSONValue* Find(StringView key) const;
	JSONValue* Find(StringView key);

	CR_FORCEINLINE bool Contains(StringView key) const
	{
		return Find(key) != nullptr;
	}

	JSONValue& Set(StringView key, JSONValue value);

	JSONValue& operator[](StringView key);

	const JSONValue& operator[](StringView key) const;

	bool Erase(StringView key);

	JSONObject& Merge(const JSONObject& other);

	JSONObject& MergeDeep(const JSONObject& other);

	bool operator==(const JSONObject& other) const;

	CR_FORCEINLINE ConstMemberIterator begin() const
	{
		return mMembers.begin();
	}

	CR_FORCEINLINE ConstMemberIterator end() const
	{
		return mMembers.end();
	}

	CR_FORCEINLINE MemberIterator begin()
	{
		return mMembers.begin();
	}

	CR_FORCEINLINE MemberIterator end()
	{
		return mMembers.end();
	}

private:
	size_t LowerBound(StringView key) const;

	Array<Member> mMembers;
};

Result<JSONValue> ParseJSON(StringView text);

String WriteJSON(const JSONValue& value, bool pretty = false);

} // namespace CR
