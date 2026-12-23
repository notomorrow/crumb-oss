// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Json/JSON.hpp>

#include <Core/Assert.hpp>
#include <Core/Format.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>

namespace CR {

namespace {

constexpr uint32 kMaxParseDepth = 128;

constexpr float64 kMaxExactInteger = 9007199254740992.0;

StringView SplitPathKey(StringView path, StringView& out_rest)
{
	const size_t dot = path.Find('.');

	if (dot == kInvalidIndex)
	{
		out_rest = StringView();

		return path;
	}

	out_rest = path.Substring(dot + 1);

	return path.Substring(0, dot);
}

void AppendEscaped(String& out, StringView text)
{
	out.PushBack('"');

	for (const char character : text)
	{
		switch (character)
		{
		case '"':
			out.Append("\\\"");
			break;
		case '\\':
			out.Append("\\\\");
			break;
		case '\b':
			out.Append("\\b");
			break;
		case '\f':
			out.Append("\\f");
			break;
		case '\n':
			out.Append("\\n");
			break;
		case '\r':
			out.Append("\\r");
			break;
		case '\t':
			out.Append("\\t");
			break;
		default:
			if (static_cast<uint8>(character) < 0x20)
			{
				out.Append(Format("\\u{:04x}", static_cast<uint32>(static_cast<uint8>(character))).View());
			}
			else
			{
				out.PushBack(character);
			}

			break;
		}
	}

	out.PushBack('"');
}

void AppendNumber(String& out, float64 number)
{
	if (!std::isfinite(number))
	{
		out.Append("null");

		return;
	}

	char buffer[64];
	std::to_chars_result written{};

	if (std::trunc(number) == number && std::abs(number) < kMaxExactInteger)
	{
		written = std::to_chars(buffer, buffer + sizeof(buffer), static_cast<int64>(number));
	}
	else if (static_cast<float64>(static_cast<float32>(number)) == number)
	{
		written = std::to_chars(buffer, buffer + sizeof(buffer), static_cast<float32>(number));
	}
	else
	{
		written = std::to_chars(buffer, buffer + sizeof(buffer), number);
	}

	out.Append(StringView(buffer, static_cast<size_t>(written.ptr - buffer)));
}

void AppendIndent(String& out, bool pretty, uint32 depth)
{
	if (!pretty)
	{
		return;
	}

	out.PushBack('\n');

	for (uint32 level = 0; level < depth; ++level)
	{
		out.Append("  ");
	}
}

void AppendValue(String& out, const JSONValue& value, bool pretty, uint32 depth)
{
	switch (value.GetType())
	{
	case EJSONType::Undefined:
	case EJSONType::Null:
		out.Append("null");
		break;
	case EJSONType::Bool:
		out.Append(value.AsBool() ? "true" : "false");
		break;
	case EJSONType::Number:
		AppendNumber(out, value.AsNumber());
		break;
	case EJSONType::String:
		AppendEscaped(out, value.AsString().View());
		break;
	case EJSONType::Array:
	{
		const JSONArray& array = value.AsArray();
		out.PushBack('[');

		for (size_t index = 0; index < array.Size(); ++index)
		{
			if (index != 0)
			{
				out.PushBack(',');
			}

			AppendIndent(out, pretty, depth + 1);
			AppendValue(out, array[index], pretty, depth + 1);
		}

		if (!array.IsEmpty())
		{
			AppendIndent(out, pretty, depth);
		}

		out.PushBack(']');
		break;
	}
	case EJSONType::Object:
	{
		const JSONObject& object = value.AsObject();
		out.PushBack('{');
		bool first = true;

		for (const JSONObject::Member& member : object)
		{
			if (!first)
			{
				out.PushBack(',');
			}

			first = false;
			AppendIndent(out, pretty, depth + 1);
			AppendEscaped(out, member.Key.View());
			out.Append(pretty ? ": " : ":");
			AppendValue(out, member.Value, pretty, depth + 1);
		}

		if (!object.IsEmpty())
		{
			AppendIndent(out, pretty, depth);
		}

		out.PushBack('}');
		break;
	}
	}
}

void AppendUtf8(String& out, uint32 code_point)
{
	if (code_point < 0x80)
	{
		out.PushBack(static_cast<char>(code_point));
	}
	else if (code_point < 0x800)
	{
		out.PushBack(static_cast<char>(0xC0 | (code_point >> 6)));
		out.PushBack(static_cast<char>(0x80 | (code_point & 0x3F)));
	}
	else if (code_point < 0x10000)
	{
		out.PushBack(static_cast<char>(0xE0 | (code_point >> 12)));
		out.PushBack(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
		out.PushBack(static_cast<char>(0x80 | (code_point & 0x3F)));
	}
	else
	{
		out.PushBack(static_cast<char>(0xF0 | (code_point >> 18)));
		out.PushBack(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
		out.PushBack(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
		out.PushBack(static_cast<char>(0x80 | (code_point & 0x3F)));
	}
}

class JSONParser
{
public:
	explicit JSONParser(StringView text) : mText(text) {}

	Result<JSONValue> Parse()
	{
		CR_TRY_ASSIGN(JSONValue value, ParseValue(0));
		SkipSpace();

		if (mPosition != mText.Size())
		{
			return Fail("Unexpected text after the value");
		}

		return value;
	}

private:
	Error Fail(StringView message) const
	{
		uint32 line = 1;
		uint32 column = 1;

		for (size_t index = 0; index < mPosition && index < mText.Size(); ++index)
		{
			if (mText[index] == '\n')
			{
				++line;
				column = 1;
			}
			else
			{
				++column;
			}
		}

		return Error(Format("{} at line {}, column {}", message, line, column));
	}

	void SkipSpace()
	{
		while (mPosition < mText.Size())
		{
			const char character = mText[mPosition];

			if (character != ' ' && character != '\t' && character != '\n' && character != '\r')
			{
				return;
			}

			++mPosition;
		}
	}

	bool Consume(StringView word)
	{
		if (mText.Size() - mPosition >= word.Size() && mText.Substring(mPosition, word.Size()) == word)
		{
			mPosition += word.Size();

			return true;
		}

		return false;
	}

	Result<JSONValue> ParseValue(uint32 depth)
	{
		if (depth > kMaxParseDepth)
		{
			return Fail("Nested too deeply");
		}

		SkipSpace();

		if (mPosition >= mText.Size())
		{
			return Fail("Expected a value");
		}

		const char character = mText[mPosition];

		switch (character)
		{
		case '{':
			return ParseObject(depth);
		case '[':
			return ParseArray(depth);
		case '"':
		{
			CR_TRY_ASSIGN(String text, ParseString());

			return JSONValue(std::move(text));
		}
		case 't':
			if (Consume("true"))
			{
				return JSONValue(true);
			}

			break;
		case 'f':
			if (Consume("false"))
			{
				return JSONValue(false);
			}

			break;
		case 'n':
			if (Consume("null"))
			{
				return JSONValue(JSONNull());
			}

			break;
		default:
			if (character == '-' || (character >= '0' && character <= '9'))
			{
				return ParseNumber();
			}

			break;
		}

		return Fail("Expected a value");
	}

	Result<JSONValue> ParseNumber()
	{
		const size_t start = mPosition;

		while (mPosition < mText.Size())
		{
			const char character = mText[mPosition];
			const bool part = (character >= '0' && character <= '9') ||
			                  character == '-' ||
			                  character == '+' ||
			                  character == '.' ||
			                  character == 'e' ||
			                  character == 'E';

			if (!part)
			{
				break;
			}

			++mPosition;
		}

		float64 number = 0.0;
		const char* first = mText.Data() + start;
		const char* last = mText.Data() + mPosition;
		const std::from_chars_result parsed = std::from_chars(first, last, number);

		if (parsed.ec != std::errc() || parsed.ptr != last)
		{
			mPosition = start;

			return Fail("Malformed number");
		}

		return JSONValue(number);
	}

	Result<uint32> ParseHex4()
	{
		if (mText.Size() - mPosition < 4)
		{
			return Fail("Expected four hex digits");
		}

		uint32 value = 0;
		const std::from_chars_result parsed =
			std::from_chars(mText.Data() + mPosition, mText.Data() + mPosition + 4, value, 16);

		if (parsed.ec != std::errc() || parsed.ptr != mText.Data() + mPosition + 4)
		{
			return Fail("Expected four hex digits");
		}

		mPosition += 4;

		return value;
	}

	Result<String> ParseString()
	{
		++mPosition;
		String text;

		while (mPosition < mText.Size())
		{
			const char character = mText[mPosition++];

			if (character == '"')
			{
				return text;
			}

			if (static_cast<uint8>(character) < 0x20)
			{
				--mPosition;

				return Fail("Control character in a string");
			}

			if (character != '\\')
			{
				text.PushBack(character);
				continue;
			}

			if (mPosition >= mText.Size())
			{
				break;
			}

			const char escape = mText[mPosition++];

			switch (escape)
			{
			case '"':
			case '\\':
			case '/':
				text.PushBack(escape);
				break;
			case 'b':
				text.PushBack('\b');
				break;
			case 'f':
				text.PushBack('\f');
				break;
			case 'n':
				text.PushBack('\n');
				break;
			case 'r':
				text.PushBack('\r');
				break;
			case 't':
				text.PushBack('\t');
				break;
			case 'u':
			{
				CR_TRY_ASSIGN(uint32 code_point, ParseHex4());

				if (code_point >= 0xD800 && code_point <= 0xDBFF && Consume("\\u"))
				{
					CR_TRY_ASSIGN(const uint32 low, ParseHex4());

					if (low < 0xDC00 || low > 0xDFFF)
					{
						return Fail("Unpaired surrogate");
					}

					code_point = 0x10000 + ((code_point - 0xD800) << 10) + (low - 0xDC00);
				}

				AppendUtf8(text, code_point);
				break;
			}
			default:
				--mPosition;

				return Fail("Unknown escape");
			}
		}

		return Fail("Unterminated string");
	}

	Result<JSONValue> ParseArray(uint32 depth)
	{
		++mPosition;
		JSONArray array;
		SkipSpace();

		if (Consume("]"))
		{
			return JSONValue(std::move(array));
		}

		for (;;)
		{
			CR_TRY_ASSIGN(JSONValue element, ParseValue(depth + 1));
			array.PushBack(std::move(element));
			SkipSpace();

			if (Consume("]"))
			{
				return JSONValue(std::move(array));
			}

			if (!Consume(","))
			{
				return Fail("Expected , or ]");
			}
		}
	}

	Result<JSONValue> ParseObject(uint32 depth)
	{
		++mPosition;
		JSONObject object;
		SkipSpace();

		if (Consume("}"))
		{
			return JSONValue(std::move(object));
		}

		for (;;)
		{
			SkipSpace();

			if (mPosition >= mText.Size() || mText[mPosition] != '"')
			{
				return Fail("Expected a member name");
			}

			CR_TRY_ASSIGN(String key, ParseString());
			SkipSpace();

			if (!Consume(":"))
			{
				return Fail("Expected :");
			}

			CR_TRY_ASSIGN(JSONValue value, ParseValue(depth + 1));
			object.Set(key.View(), std::move(value));
			SkipSpace();

			if (Consume("}"))
			{
				return JSONValue(std::move(object));
			}

			if (!Consume(","))
			{
				return Fail("Expected , or }");
			}
		}
	}

	StringView mText;
	size_t mPosition = 0;
};

} // namespace

JSONValue::JSONValue(JSONArray array)
	: mType(EJSONType::Array), mpArray(MakeUnique<JSONArray>(std::move(array)))
{
}

JSONValue::JSONValue(JSONObject object)
	: mType(EJSONType::Object), mpObject(MakeUnique<JSONObject>(std::move(object)))
{
}

JSONValue::JSONValue(const JSONValue& other)
	: mType(other.mType), mbBool(other.mbBool), mNumber(other.mNumber), mString(other.mString)
{
	if (other.mpArray != nullptr)
	{
		mpArray = MakeUnique<JSONArray>(*other.mpArray);
	}

	if (other.mpObject != nullptr)
	{
		mpObject = MakeUnique<JSONObject>(*other.mpObject);
	}
}

JSONValue& JSONValue::operator=(const JSONValue& other)
{
	if (this != &other)
	{
		JSONValue copy(other);
		*this = std::move(copy);
	}

	return *this;
}

JSONValue::~JSONValue() = default;

bool JSONValue::AsBool() const
{
	CR_ASSERT(IsBool(), "The JSON value isn't a bool");

	return mbBool;
}

float64 JSONValue::AsNumber() const
{
	CR_ASSERT(IsNumber(), "The JSON value isn't a number");

	return mNumber;
}

const String& JSONValue::AsString() const
{
	CR_ASSERT(IsString(), "The JSON value isn't a string");

	return mString;
}

String& JSONValue::AsString()
{
	CR_ASSERT(IsString(), "The JSON value isn't a string");

	return mString;
}

const JSONArray& JSONValue::AsArray() const
{
	CR_ASSERT(IsArray(), "The JSON value isn't an array");

	return *mpArray;
}

JSONArray& JSONValue::AsArray()
{
	CR_ASSERT(IsArray(), "The JSON value isn't an array");

	return *mpArray;
}

const JSONObject& JSONValue::AsObject() const
{
	CR_ASSERT(IsObject(), "The JSON value isn't an object");

	return *mpObject;
}

JSONObject& JSONValue::AsObject()
{
	CR_ASSERT(IsObject(), "The JSON value isn't an object");

	return *mpObject;
}

bool JSONValue::ToBool(bool default_value) const
{
	switch (mType)
	{
	case EJSONType::Bool:
		return mbBool;
	case EJSONType::Number:
		return mNumber != 0.0;
	case EJSONType::String:
		if (EqualsIgnoreAsciiCase(mString.View(), "true"))
		{
			return true;
		}

		if (EqualsIgnoreAsciiCase(mString.View(), "false"))
		{
			return false;
		}

		break;
	default:
		break;
	}

	return default_value;
}

float64 JSONValue::ToNumber(float64 default_value) const
{
	switch (mType)
	{
	case EJSONType::Number:
		return mNumber;
	case EJSONType::Bool:
		return mbBool ? 1.0 : 0.0;
	case EJSONType::String:
	{
		float64 number = 0.0;
		const char* first = mString.Data();
		const char* last = first + mString.Size();
		const std::from_chars_result parsed = std::from_chars(first, last, number);

		if (parsed.ec == std::errc() && parsed.ptr == last)
		{
			return number;
		}

		break;
	}
	default:
		break;
	}

	return default_value;
}

int32 JSONValue::ToInt32(int32 default_value) const
{
	return static_cast<int32>(ToNumber(static_cast<float64>(default_value)));
}

int64 JSONValue::ToInt64(int64 default_value) const
{
	return static_cast<int64>(ToNumber(static_cast<float64>(default_value)));
}

uint32 JSONValue::ToUInt32(uint32 default_value) const
{
	return static_cast<uint32>(std::max(ToNumber(static_cast<float64>(default_value)), 0.0));
}

uint64 JSONValue::ToUInt64(uint64 default_value) const
{
	return static_cast<uint64>(std::max(ToNumber(static_cast<float64>(default_value)), 0.0));
}

float32 JSONValue::ToFloat(float32 default_value) const
{
	return static_cast<float32>(ToNumber(static_cast<float64>(default_value)));
}

String JSONValue::ToString(bool representation) const
{
	if (mType == EJSONType::String && !representation)
	{
		return mString;
	}

	if (IsNullOrUndefined() && !representation)
	{
		return String();
	}

	return WriteJSON(*this);
}

const JSONValue& JSONValue::operator[](size_t index) const
{
	if (!IsArray() || index >= mpArray->Size())
	{
		return Undefined();
	}

	return (*mpArray)[index];
}

const JSONValue& JSONValue::operator[](StringView key) const
{
	if (!IsObject())
	{
		return Undefined();
	}

	const JSONValue* member = mpObject->Find(key);

	return member != nullptr ? *member : Undefined();
}

const JSONValue& JSONValue::Get(StringView path) const
{
	StringView rest;
	const StringView key = SplitPathKey(path, rest);
	const JSONValue& member = (*this)[key];

	if (rest.IsEmpty() || member.IsUndefined())
	{
		return member;
	}

	return member.Get(rest);
}

void JSONValue::Set(StringView path, JSONValue value)
{
	if (!IsObject())
	{
		*this = JSONValue(JSONObject());
	}

	StringView rest;
	const StringView key = SplitPathKey(path, rest);

	if (rest.IsEmpty())
	{
		mpObject->Set(key, std::move(value));

		return;
	}

	(*mpObject)[key].Set(rest, std::move(value));
}

bool JSONValue::operator==(const JSONValue& other) const
{
	if (mType != other.mType)
	{
		return false;
	}

	switch (mType)
	{
	case EJSONType::Undefined:
	case EJSONType::Null:
		return true;
	case EJSONType::Bool:
		return mbBool == other.mbBool;
	case EJSONType::Number:
		return mNumber == other.mNumber;
	case EJSONType::String:
		return mString == other.mString;
	case EJSONType::Array:
		return *mpArray == *other.mpArray;
	case EJSONType::Object:
		return *mpObject == *other.mpObject;
	}

	return false;
}

const JSONValue& JSONValue::Undefined()
{
	static const JSONValue sUndefined{};

	return sUndefined;
}

size_t JSONObject::LowerBound(StringView key) const
{
	ConstMemberIterator found = std::lower_bound(mMembers.begin(), mMembers.end(), key, [](const Member& member, StringView value) {
		return member.Key.View() < value;
	});

	return static_cast<size_t>(found - mMembers.begin());
}

const JSONValue* JSONObject::Find(StringView key) const
{
	const size_t index = LowerBound(key);

	if (index < mMembers.Size() && mMembers[index].Key.View() == key)
	{
		return &mMembers[index].Value;
	}

	return nullptr;
}

JSONValue* JSONObject::Find(StringView key)
{
	return const_cast<JSONValue*>(static_cast<const JSONObject*>(this)->Find(key));
}

JSONObject::JSONObject(std::initializer_list<Member> members)
{
	for (const Member& member : members)
	{
		(void)Set(member.Key.View(), member.Value);
	}
}

JSONValue& JSONObject::Set(StringView key, JSONValue value)
{
	JSONValue& member = (*this)[key];
	member = std::move(value);

	return member;
}

JSONValue& JSONObject::operator[](StringView key)
{
	const size_t index = LowerBound(key);

	if (index < mMembers.Size() && mMembers[index].Key.View() == key)
	{
		return mMembers[index].Value;
	}

	return mMembers.Insert(index, Member{key, JSONValue()}).Value;
}

const JSONValue& JSONObject::operator[](StringView key) const
{
	const JSONValue* member = Find(key);

	return member != nullptr ? *member : JSONValue::Undefined();
}

bool JSONObject::Erase(StringView key)
{
	const size_t index = LowerBound(key);

	if (index < mMembers.Size() && mMembers[index].Key.View() == key)
	{
		mMembers.EraseAt(index);

		return true;
	}

	return false;
}

JSONObject& JSONObject::Merge(const JSONObject& other)
{
	for (const Member& member : other)
	{
		Set(member.Key.View(), member.Value);
	}

	return *this;
}

JSONObject& JSONObject::MergeDeep(const JSONObject& other)
{
	for (const Member& member : other)
	{
		JSONValue& mine = (*this)[member.Key.View()];

		if (mine.IsObject() && member.Value.IsObject())
		{
			mine.AsObject().MergeDeep(member.Value.AsObject());
		}
		else
		{
			mine = member.Value;
		}
	}

	return *this;
}

bool JSONObject::operator==(const JSONObject& other) const
{
	if (mMembers.Size() != other.mMembers.Size())
	{
		return false;
	}

	for (size_t index = 0; index < mMembers.Size(); ++index)
	{
		if (mMembers[index].Key != other.mMembers[index].Key || !(mMembers[index].Value == other.mMembers[index].Value))
		{
			return false;
		}
	}

	return true;
}

Result<JSONValue> ParseJSON(StringView text)
{
	JSONParser parser(text);

	return parser.Parse();
}

String WriteJSON(const JSONValue& value, bool pretty)
{
	String out;
	AppendValue(out, value, pretty, 0);

	return out;
}

} // namespace CR
