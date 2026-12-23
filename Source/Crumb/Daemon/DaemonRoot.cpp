// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/DaemonRoot.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR::Daemon {

namespace {

constexpr uint32 kCommandReaderCount = 1;

} // namespace

Result<> OpenRootDepot(Depot& depot, StringView root, StringView command)
{
	if (root.IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd {} needs -Root <folder>", command);
	}

	CR_TRY(depot.Open(root, kCommandReaderCount));

	return {};
}

Result<StringView> GetPositionalWord(size_t index, StringView usage)
{
	const Span<const String> words = GetPositionalArgs();

	if (index >= words.Size())
	{
		return CR_MAKE_ERROR("Usage: crumbd {}", usage);
	}

	return words[index].View();
}

Result<> CheckPositionalWordCount(size_t expected, StringView usage)
{
	if (GetPositionalArgs().Size() != expected)
	{
		return CR_MAKE_ERROR("Usage: crumbd {}", usage);
	}

	return {};
}

String FormatDaemonBytes(uint64 bytes)
{
	if (bytes >= kGiB)
	{
		return Format("{:.2f} GiB", static_cast<double>(bytes) / static_cast<double>(kGiB));
	}

	if (bytes >= kMiB)
	{
		return Format("{:.2f} MiB", static_cast<double>(bytes) / static_cast<double>(kMiB));
	}

	if (bytes >= kKiB)
	{
		return Format("{:.1f} KiB", static_cast<double>(bytes) / static_cast<double>(kKiB));
	}

	return Format("{} B", bytes);
}

String FormatDaemonDuration(uint64 seconds)
{
	if (seconds >= 86400)
	{
		const uint64 days = seconds / 86400;
		const uint64 hours = (seconds % 86400) / 3600;

		return hours > 0 ? Format("{}d {}h", days, hours) : Format("{}d", days);
	}

	if (seconds >= 3600)
	{
		const uint64 hours = seconds / 3600;
		const uint64 minutes = (seconds % 3600) / 60;

		return minutes > 0 ? Format("{}h {}m", hours, minutes) : Format("{}h", hours);
	}

	if (seconds >= 60)
	{
		return Format("{}m", seconds / 60);
	}

	return Format("{}s", seconds);
}

} // namespace CR::Daemon
