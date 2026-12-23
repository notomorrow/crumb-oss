// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>

#include <cstddef>

namespace CR {



class ContentHasher
{
public:
	ContentHasher();
	ContentHasher(const ContentHasher& other);
	ContentHasher& operator=(const ContentHasher& other);

	
	void Update(ConstByteView bytes);

	
	ContentHash Finish() const;

	
	void Reset();

private:
	
	static constexpr size_t kStateSize = 1920;

	alignas(8) std::byte mState[kStateSize];
};


ContentHash HashContent(ConstByteView bytes);

} // namespace CR
