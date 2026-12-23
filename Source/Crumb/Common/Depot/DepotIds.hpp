// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Types.hpp>

#include <concepts>
#include <format>
#include <utility>

namespace CR {

enum class ChangeId : uint64;
enum class PendingChangeId : uint64;

enum class FileId : uint64;
enum class StreamId : uint64;
enum class DepotId : uint64;
enum class WorkspaceId : uint64;
enum class UserId : uint64;
enum class StackId : uint64;

inline constexpr char kPendingChangePrefix = 'p';

template <typename T>
concept IsDepotId = std::same_as<T, ChangeId> ||
                    std::same_as<T, PendingChangeId> ||
                    std::same_as<T, FileId> ||
                    std::same_as<T, StreamId> ||
                    std::same_as<T, DepotId> ||
                    std::same_as<T, WorkspaceId> ||
                    std::same_as<T, UserId> ||
                    std::same_as<T, StackId>;

} // namespace CR

template <CR::IsDepotId T>
struct std::formatter<T, char> : std::formatter<CR::uint64, char>
{
	template <typename FormatContext>
	auto format(T id, FormatContext& context) const
	{
		if constexpr (std::same_as<T, CR::PendingChangeId>)
		{
			auto out = context.out();
			*out++ = CR::kPendingChangePrefix;
			context.advance_to(out);
		}

		return std::formatter<CR::uint64, char>::format(std::to_underlying(id), context);
	}
};
