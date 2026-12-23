// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Logging/LoggerFwd.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <atomic>
#include <concepts>
#include <format>
#include <source_location>
#include <type_traits>

namespace CR {

inline constexpr ELogLevel kDefaultLogLevel = ELogLevel::Info;

consteval ELogLevel LogLevelFloor()
{
	if constexpr (CR_BUILD_DEBUG || CR_BUILD_DEVELOPMENT)
	{
		return ELogLevel::Debug;
	}
	else if constexpr (CR_BUILD_SHIPPING)
	{
		return ELogLevel::Info;
	}
	else
	{
		return ELogLevel::Verbose;
	}
}

template <ELogLevel Level, ELogLevel Ceiling>
consteval bool IsLogLevelCompiled()
{
	return static_cast<uint8>(Level) <= static_cast<uint8>(LogLevelFloor()) &&
	       static_cast<uint8>(Level) <= static_cast<uint8>(Ceiling);
}

class LogChannelBase
{
public:
	LogChannelBase() = default;

	explicit LogChannelBase(StringView name, LogChannelBase* parent_channel = nullptr)
		: Name(name), pParentChannel(parent_channel)
	{
	}

	LogChannelBase(StringView name, LogChannelBase* parent_channel, ELogLevel level)
		: Name(name), pParentChannel(parent_channel), mLevel(static_cast<uint8>(level))
	{
	}

	LogChannelBase(const LogChannelBase&) = delete;
	LogChannelBase& operator=(const LogChannelBase&) = delete;

	CR_FORCEINLINE ELogLevel GetLevel() const
	{
		return static_cast<ELogLevel>(mLevel.load(std::memory_order_relaxed));
	}

	CR_FORCEINLINE void SetLevel(ELogLevel level)
	{
		mLevel.store(static_cast<uint8>(level), std::memory_order_relaxed);
	}

	StringView Name;
	LogChannelBase* pParentChannel = nullptr;

private:
	std::atomic<uint8> mLevel{static_cast<uint8>(kDefaultLogLevel)};
};

CR_FORCEINLINE bool ShouldLog(const LogChannelBase& channel, ELogLevel level)
{
	return static_cast<uint8>(level) <= static_cast<uint8>(channel.GetLevel());
}

template <typename... Args>
struct LogFormat
{
#if CR_BUILD_SHIPPING
	template <typename T>
		requires std::convertible_to<const T&, std::string_view>
	consteval LogFormat(const T& format) : Format(format)
	{
	}

	CR_FORCEINLINE const char* GetFile() const
	{
		return nullptr;
	}

	CR_FORCEINLINE int32 GetLine() const
	{
		return 0;
	}

	std::format_string<Args...> Format;
#else
	template <typename T>
		requires std::convertible_to<const T&, std::string_view>
	consteval LogFormat(const T& format, std::source_location location = std::source_location::current())
		: Format(format), Location(location)
	{
	}

	CR_FORCEINLINE const char* GetFile() const
	{
		return Location.file_name();
	}

	CR_FORCEINLINE int32 GetLine() const
	{
		return static_cast<int32>(Location.line());
	}

	std::format_string<Args...> Format;
	std::source_location Location;
#endif
};

template <typename... Args>
using LogFormatFor = LogFormat<std::type_identity_t<Args>...>;

template <typename T>
concept IsTemporaryLogString = std::same_as<std::remove_cv_t<T>, String>;

void LogFormatted(
	const LogChannelBase& channel,
	ELogLevel level,
	const char* file_name,
	int32 line_number,
	StringView format,
	std::format_args args);

[[noreturn]] void LogFatalFormatted(
	const LogChannelBase& channel,
	const char* file_name,
	int32 line_number,
	StringView format,
	std::format_args args);

template <ELogLevel Ceiling = ELogLevel::Debug>
class LogChannel : public LogChannelBase
{
public:
	explicit LogChannel(StringView name, LogChannelBase* parent_channel = nullptr)
		: LogChannelBase(name, parent_channel)
	{
	}

	LogChannel(StringView name, LogChannelBase* parent_channel, ELogLevel level)
		: LogChannelBase(name, parent_channel, level)
	{
	}

	template <typename... Args>
		requires(!IsTemporaryLogString<Args> && ...)
	CR_FORCEINLINE void Error(LogFormatFor<Args...> format, Args&&... args) const
	{
		Write<ELogLevel::Error>(format, args...);
	}

	template <typename... Args>
		requires(!IsTemporaryLogString<Args> && ...)
	CR_FORCEINLINE void Warning(LogFormatFor<Args...> format, Args&&... args) const
	{
		Write<ELogLevel::Warning>(format, args...);
	}

	template <typename... Args>
		requires(!IsTemporaryLogString<Args> && ...)
	CR_FORCEINLINE void Info(LogFormatFor<Args...> format, Args&&... args) const
	{
		Write<ELogLevel::Info>(format, args...);
	}

	template <typename... Args>
		requires(!IsTemporaryLogString<Args> && ...)
	CR_FORCEINLINE void Verbose(LogFormatFor<Args...> format, Args&&... args) const
	{
		Write<ELogLevel::Verbose>(format, args...);
	}

	template <typename... Args>
		requires(!IsTemporaryLogString<Args> && ...)
	CR_FORCEINLINE void Debug(LogFormatFor<Args...> format, Args&&... args) const
	{
		Write<ELogLevel::Debug>(format, args...);
	}

	template <typename... Args>
		requires(!IsTemporaryLogString<Args> && ...)
	[[noreturn]] void Fatal(LogFormatFor<Args...> format, Args&&... args) const
	{
		LogFatalFormatted(
			*this,
			format.GetFile(),
			format.GetLine(),
			format.Format.get(),
			std::make_format_args(args...));
	}

private:
	template <ELogLevel Level, typename Format, typename... Args>
	CR_FORCEINLINE void Write(const Format& format, Args&... args) const
	{
		if constexpr (IsLogLevelCompiled<Level, Ceiling>())
		{
			if (ShouldLog(*this, Level))
			{
				LogFormatted(
					*this,
					Level,
					format.GetFile(),
					format.GetLine(),
					format.Format.get(),
					std::make_format_args(args...));
			}
		}
	}
};

} // namespace CR
