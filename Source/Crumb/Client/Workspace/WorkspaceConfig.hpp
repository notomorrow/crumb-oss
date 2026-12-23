// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/WorkspaceView.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

namespace CR {

struct MergeToolEntry
{
	String Pattern;
	String Command;

	bool operator==(const MergeToolEntry& other) const = default;
};

struct WorkspaceConfig
{
	static constexpr uint32 kDefaultTransferConnections = 8;
	static constexpr uint32 kMaxTransferConnections = 64;
	static constexpr uint64 kDefaultCacheMaxSize = 4 * kGiB;

public:
	String Server;
	String Name;
	String Stream;

	WorkspaceView View;
	ELineEndings LineEndings = ELineEndings::Native;

	uint32 TransferConnections = kDefaultTransferConnections;
	uint64 CacheMaxSize = kDefaultCacheMaxSize;
	Array<MergeToolEntry> MergeTools;

public:
	static Result<WorkspaceConfig> Parse(StringView text, StringView file_name);
	static Result<WorkspaceConfig> Load(StringView path);

	StringView FindMergeTool(StringView stream_path) const;

	Result<> Validate() const;
	String ToText() const;
	Result<> Save(StringView path) const;
};

Result<ELineEndings> ParseLineEndings(StringView text);
StringView FormatLineEndings(ELineEndings line_endings);

Result<> ValidateStreamRoot(StringView stream);

} // namespace CR
