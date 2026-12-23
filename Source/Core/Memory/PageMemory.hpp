// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Types.hpp>

namespace CR {

size_t GetPageSize();

void* AllocatePages(size_t size);
void FreePages(void* pointer, size_t size);

bool ProtectPagesNoAccess(void* pointer, size_t size);

} // namespace CR
