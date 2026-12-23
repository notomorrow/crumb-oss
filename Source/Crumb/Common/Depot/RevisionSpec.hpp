// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Variant.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>

namespace CR {

struct RevisionAtChange
{
	ChangeId Change = {};

	bool operator==(const RevisionAtChange& other) const = default;
};

struct RevisionNumber
{
	uint32 Number = 0;

	bool operator==(const RevisionNumber& other) const = default;
};

struct RevisionHead
{
	bool operator==(const RevisionHead& other) const = default;
};

struct RevisionHave
{
	bool operator==(const RevisionHave& other) const = default;
};

struct RevisionNone
{
	bool operator==(const RevisionNone& other) const = default;
};

struct RevisionShelf
{
	PendingChangeId Change = {};

	bool operator==(const RevisionShelf& other) const = default;
};

using RevisionSelector = Variant<RevisionAtChange, RevisionNumber, RevisionHead, RevisionHave, RevisionNone, RevisionShelf>;

struct RevisionSpec
{
	String Path;
	RevisionSelector Revision;

	static Result<RevisionSpec> Parse(StringView text);

	CR_FORCEINLINE bool HasRevision() const
	{
		return Revision.HasValue();
	}

	String ToString() const;
};

} // namespace CR
