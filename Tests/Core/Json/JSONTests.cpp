// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Json/JSON.hpp>

using namespace CR;

TEST_CASE("JSON parses every kind of value and writes it back the same")
{
	const StringView text = R"({"a":[1,2.5,-3e2,true,false,null],"b":{"c":"d\n\"e\""},"empty":{},"list":[]})";
	Result<JSONValue> parsed = ParseJSON(text);
	REQUIRE(parsed.has_value());

	const JSONValue& value = *parsed;
	REQUIRE(value.IsObject());
	CHECK(value["a"].IsArray());
	CHECK(value["a"][0].AsNumber() == 1.0);
	CHECK(value["a"][1].AsNumber() == 2.5);
	CHECK(value["a"][2].AsNumber() == -300.0);
	CHECK(value["a"][3].AsBool());
	CHECK(value["a"][5].IsNull());
	CHECK(value["a"][6].IsUndefined());
	CHECK(value["b"]["c"].AsString() == StringView("d\n\"e\""));
	CHECK(value.Get("b.c").AsString() == StringView("d\n\"e\""));
	CHECK(value["missing"].IsUndefined());

	const StringView written = R"({"a":[1,2.5,-300,true,false,null],"b":{"c":"d\n\"e\""},"empty":{},"list":[]})";
	CHECK(WriteJSON(value) == written);

	Result<JSONValue> reparsed = ParseJSON(WriteJSON(value, true).View());
	REQUIRE(reparsed.has_value());
	CHECK(*reparsed == value);
}

TEST_CASE("JSON writes whole numbers without a fraction and others at their shortest")
{
	CHECK(WriteJSON(JSONValue(3)) == StringView("3"));
	CHECK(WriteJSON(JSONValue(-42.0)) == StringView("-42"));
	CHECK(WriteJSON(JSONValue(0.12f)) == StringView("0.12"));
	CHECK(WriteJSON(JSONValue(0.1)) == StringView("0.1"));
	CHECK(WriteJSON(JSONValue(1e300)) == StringView("1e+300"));
	CHECK(WriteJSON(JSONValue(std::numeric_limits<float64>::infinity())) == StringView("null"));
	CHECK(WriteJSON(JSONValue()) == StringView("null"));
}

TEST_CASE("JSON reads escapes, surrogate pairs and control characters")
{
	Result<JSONValue> parsed = ParseJSON(R"("\u00e9\ud83d\ude00\t\/")");
	REQUIRE(parsed.has_value());
	CHECK(parsed->AsString() == StringView("\xc3\xa9\xf0\x9f\x98\x80\t/"));
	CHECK(WriteJSON(JSONValue(StringView("a\x01" "b"))) == StringView("\"a\\u0001b\""));
}

TEST_CASE("JSON refuses malformed text with where it went wrong")
{
	const StringView bad[] = {"", "{", "[1,]", "{\"a\" 1}", "tru", "\"unterminated", "1 2", "{\"a\":01x}", "\"\\q\""};

	for (const StringView text : bad)
	{
		CAPTURE(text);
		CHECK_FALSE(ParseJSON(text).has_value());
	}

	Result<JSONValue> error = ParseJSON("{\n  \"a\": ]\n}");
	REQUIRE_FALSE(error.has_value());
	CHECK(error.error().Message().Find("line 2") != kInvalidIndex);

	String too_deep;

	for (uint32 index = 0; index < 600; ++index)
	{
		too_deep.PushBack('[');
	}

	CHECK_FALSE(ParseJSON(too_deep.View()).has_value());

	String deep;

	for (uint32 index = 0; index < 128; ++index)
	{
		deep.PushBack('[');
	}

	for (uint32 index = 0; index < 128; ++index)
	{
		deep.PushBack(']');
	}

	CHECK(ParseJSON(deep.View()).has_value());
}

TEST_CASE("JSON objects keep members sorted, set by path and merge deeply")
{
	JSONValue value;
	value.Set("camera.position.x", 1);
	value.Set("camera.fov", 60);
	value.Set("name", "Box");

	CHECK(value.Get("camera.position.x").ToInt32() == 1);
	CHECK(WriteJSON(value) == StringView(R"({"camera":{"fov":60,"position":{"x":1}},"name":"Box"})"));

	JSONObject patch;
	patch.Set("fov", 75);
	JSONObject position;
	position.Set("y", 2);
	patch.Set("position", JSONValue(position));
	value.AsObject()["camera"].AsObject().MergeDeep(patch);
	CHECK(value.Get("camera.fov").ToInt32() == 75);
	CHECK(value.Get("camera.position.x").ToInt32() == 1);
	CHECK(value.Get("camera.position.y").ToInt32() == 2);

	CHECK(value.AsObject().Erase("name"));
	CHECK_FALSE(value.AsObject().Contains("name"));
}

TEST_CASE("JSON values convert loosely and copy deeply")
{
	CHECK(JSONValue("12.5").ToNumber() == 12.5);
	CHECK(JSONValue("TRUE").ToBool());
	CHECK(JSONValue(true).ToInt32() == 1);
	CHECK(JSONValue("x").ToNumber(7.0) == 7.0);
	CHECK(JSONValue("text").ToString() == StringView("text"));
	CHECK(JSONValue("text").ToString(true) == StringView("\"text\""));
	CHECK(JSONValue(JSONNull()).ToString().IsEmpty());

	JSONArray array;
	array.PushBack(JSONValue(1));
	JSONValue original(array);
	JSONValue copy = original;
	copy.AsArray().PushBack(JSONValue(2));
	CHECK(original.AsArray().Size() == 1);
	CHECK(copy.AsArray().Size() == 2);
}
