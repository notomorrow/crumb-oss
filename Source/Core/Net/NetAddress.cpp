// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Net/NetAddress.hpp>

#include <Core/Format.hpp>
#include <Core/Net/NetPlatform.hpp>

namespace CR {

namespace {

bool ResolveHost(const String& host, uint16 port, sockaddr_in& out_address)
{
	addrinfo hints{};
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	hints.ai_protocol = IPPROTO_UDP;

	const String port_text = Format("{}", port);
	addrinfo* results = nullptr;

	if (getaddrinfo(host.CStr(), port_text.CStr(), &hints, &results) != 0 || results == nullptr)
	{
		return false;
	}

	out_address = *reinterpret_cast<const sockaddr_in*>(results->ai_addr);
	freeaddrinfo(results);

	return true;
}

bool ParsePort(StringView text, uint16& out_port)
{
	if (text.IsEmpty() || text.Size() > 5)
	{
		return false;
	}

	uint32 value = 0;

	for (const char c : text)
	{
		if (c < '0' || c > '9')
		{
			return false;
		}

		value = value * 10 + static_cast<uint32>(c - '0');
	}

	if (value > 0xFFFF)
	{
		return false;
	}

	out_port = static_cast<uint16>(value);

	return true;
}

} // namespace

NetAddress::NetAddress(const sockaddr_in& address) : IPv4(address.sin_addr.s_addr), Port(ntohs(address.sin_port)) {}

Result<NetAddress> NetAddress::TryResolve(StringView hostname, uint16 port)
{
	if (!InitializeNetPlatform())
	{
		return Error("The socket library can't start");
	}

	StringView host = hostname;

	if (const size_t colon = hostname.FindLast(':'); colon != kInvalidIndex)
	{
		uint16 parsed_port = 0;

		if (ParsePort(hostname.Substring(colon + 1), parsed_port))
		{
			host = hostname.Substring(0, colon);
			port = parsed_port;
		}
	}

	sockaddr_in address{};

	if (!ResolveHost(host, port, address))
	{
		return Error(Format("Failed to resolve host: {}", host));
	}

	return NetAddress(address);
}

bool NetAddress::IsLoopback() const
{
	return (ntohl(IPv4) >> 24) == 127;
}

void NetAddress::ToSockAddr(sockaddr_in& out_address) const
{
	out_address = {};
	out_address.sin_family = AF_INET;
	out_address.sin_port = htons(Port);
	out_address.sin_addr.s_addr = IPv4;
}

String NetAddress::ToString() const
{
	char buffer[INET_ADDRSTRLEN]{};
	inet_ntop(AF_INET, &IPv4, buffer, sizeof(buffer));

	return Format("{}:{}", StringView(buffer), Port);
}

} // namespace CR
