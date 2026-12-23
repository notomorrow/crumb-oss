// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/TextParsing.hpp>

#include <cmath>
#include <concepts>
#include <type_traits>

namespace CR {

struct CDFNode;

template <typename T>
concept IsArgValueType = std::same_as<T, int8> ||
                         std::same_as<T, int16> ||
                         std::same_as<T, int32> ||
                         std::same_as<T, int64> ||
                         std::same_as<T, uint8> ||
                         std::same_as<T, uint16> ||
                         std::same_as<T, uint32> ||
                         std::same_as<T, uint64> ||
                         std::same_as<T, float32> ||
                         std::same_as<T, float64> ||
                         std::same_as<T, bool> ||
                         std::same_as<T, String> ||
                         IsDeclaredEnum<T>;

template <IsArgValueType T>
bool ParseArgText(StringView text, T& out_value)
{
	if constexpr (std::same_as<T, String>)
	{
		out_value = String(text);

		return true;
	}
	else if constexpr (std::same_as<T, bool>)
	{
		if (EqualsIgnoreAsciiCase(text, "true") || text == "1")
		{
			out_value = true;

			return true;
		}

		if (EqualsIgnoreAsciiCase(text, "false") || text == "0")
		{
			out_value = false;

			return true;
		}

		return false;
	}
	else if constexpr (std::is_enum_v<T>)
	{
		for (const auto& entry : GetEnum<T>())
		{
			if (EqualsIgnoreAsciiCase(entry.Name, text))
			{
				out_value = entry.Value;

				return true;
			}
		}

		return false;
	}
	else
	{
		if (!ParseNumberText(text, out_value))
		{
			return false;
		}

		if constexpr (std::is_floating_point_v<T>)
		{
			return std::isfinite(out_value);
		}
		else
		{
			return true;
		}
	}
}

template <IsArgValueType T>
String FormatArgValue(const T& value)
{
	if constexpr (std::same_as<T, String>)
	{
		return value;
	}
	else if constexpr (std::same_as<T, bool>)
	{
		return String(value ? "true" : "false");
	}
	else if constexpr (std::is_enum_v<T>)
	{
		return GetEnum<T>().ToString(value);
	}
	else
	{
		return Format("{}", value);
	}
}

class ArgBase
{
public:
	ArgBase(const ArgBase&) = delete;
	ArgBase& operator=(const ArgBase&) = delete;

	virtual ~ArgBase();

	CR_FORCEINLINE StringView GetName() const
	{
		return mName;
	}

	CR_FORCEINLINE StringView GetHelp() const
	{
		return mHelp;
	}

	CR_FORCEINLINE bool IsSet() const
	{
		return mbSet;
	}

	virtual bool SetFromString(StringView text) = 0;

	virtual String DefaultToString() const = 0;

	virtual bool IsBool() const = 0;

	virtual void Reset() = 0;

protected:
	ArgBase(StringView name, StringView help);

	bool mbSet = false;

private:
	String mName;
	String mHelp;
};

template <IsArgValueType T>
class Arg final : public ArgBase
{
public:
	Arg(StringView name, const T& default_value, StringView help)
		: ArgBase(name, help), mValue(default_value), mDefaultValue(default_value)
	{
	}

	CR_FORCEINLINE const T& Get() const
	{
		return mValue;
	}

	bool SetFromString(StringView text) override
	{
		T value{};

		if (!ParseArgText(text, value))
		{
			return false;
		}

		mValue = std::move(value);
		mbSet = true;

		return true;
	}

	String DefaultToString() const override
	{
		return FormatArgValue(mDefaultValue);
	}

	bool IsBool() const override
	{
		return std::same_as<T, bool>;
	}

	void Reset() override
	{
		mValue = mDefaultValue;
		mbSet = false;
	}

private:
	T mValue;
	T mDefaultValue;
};

struct ArgAssignment
{
	String Name;
	String Value;
	bool bHasValue = false;
};

Array<ArgAssignment> ParseArgAssignments(
	Span<const String> args,
	StringView applet_name,
	Array<String>& out_positional);

Array<ArgAssignment> ReadArgAssignments(const CDFNode& settings);

Result<void> ApplyArgLayer(Span<const ArgAssignment> assignments, StringView applet_name = {});

Result<void> MergeArgs(Span<const String> config_files, int argc, const char* const* argv, StringView applet_name = {});

Span<const String> GetPositionalArgs();

ArgBase* FindArg(StringView name);

void DescribeArgs(StringView prefix, String& out_text);

StringView GetAppletCommandName(StringView applet_name);

void DescribeAppletArgs(StringView applet_name, String& out_text);

void ResetArgs();

} // namespace CR
