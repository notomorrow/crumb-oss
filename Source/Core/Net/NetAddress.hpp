// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Hash.hpp>
#include <Core/Macros.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

struct sockaddr_in;

namespace CR {

struct NetAddress
{
	uint32 IPv4 = 0;
	uint16 Port = 0;

public:
	NetAddress() = default;

	NetAddress(uint32 ipv4, uint16 port) : IPv4(ipv4), Port(port) {}

	explicit NetAddress(const sockaddr_in& address);

	static Result<NetAddress> TryResolve(StringView hostname, uint16 port);

	CR_FORCEINLINE explicit operator bool() const
	{
		return IPv4 != 0 || Port != 0;
	}

	CR_FORCEINLINE bool operator==(const NetAddress& other) const = default;

	CR_FORCEINLINE uint64 GetHash() const
	{
		return HashCombine(static_cast<uint64>(IPv4), static_cast<uint64>(Port));
	}

	bool IsLoopback() const;

	void ToSockAddr(sockaddr_in& out_address) const;

	String ToString() const;
};

} // namespace CR
