// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>

namespace CR {

class DepotPath;

struct TypeMapRow
{
	PathPattern Pattern;
	FileType Type;
};

class TypeMap
{
public:
	TypeMap() = default;

	Result<> AddRow(StringView pattern, StringView type);
	Result<> AddRow(PathPattern pattern, FileType type);

	Optional<FileType> Find(const DepotPath& path) const;

	CR_FORCEINLINE const Array<TypeMapRow>& Rows() const
	{
		return mRows;
	}

private:
	Array<TypeMapRow> mRows;
};

} // namespace CR
