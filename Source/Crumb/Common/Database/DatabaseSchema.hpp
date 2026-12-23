// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

namespace CR {

class Database;


Result<uint32> GetSchemaVersion(Database& database);






Result<uint32> MigrateDatabase(Database& database, Span<const StringView> steps);

} // namespace CR
