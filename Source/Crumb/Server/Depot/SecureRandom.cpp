// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/SecureRandom.hpp>

#include <Core/Format.hpp>

#if defined(_WIN32)
#	include <Windows.h>
#	include <bcrypt.h>
#	pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#	include <stdlib.h>
#else
#	include <cerrno>
#	include <unistd.h>
#endif

#include <algorithm>

namespace CR {

namespace {

#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__FreeBSD__) && !defined(__OpenBSD__) && !defined(__NetBSD__)

constexpr size_t kMaxEntropyPerCall = 256;
#endif

} // namespace

Result<> FillSecureRandom(ByteView bytes)
{
#if defined(_WIN32)
	size_t offset = 0;

	while (offset < bytes.Size())
	{
		const ULONG count = static_cast<ULONG>(std::min<size_t>(bytes.Size() - offset, 1u << 30));
		const NTSTATUS status = BCryptGenRandom(
			nullptr,
			reinterpret_cast<PUCHAR>(bytes.Data() + offset),
			count,
			BCRYPT_USE_SYSTEM_PREFERRED_RNG);

		if (status != 0)
		{
			return CR_MAKE_ERROR("BCryptGenRandom failed with status {:#x}", static_cast<uint32>(status));
		}

		offset += count;
	}

	return {};
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
	arc4random_buf(bytes.Data(), bytes.Size());

	return {};
#else
	size_t offset = 0;

	while (offset < bytes.Size())
	{
		const size_t count = std::min(bytes.Size() - offset, kMaxEntropyPerCall);

		if (getentropy(bytes.Data() + offset, count) != 0)
		{
			return CR_MAKE_ERROR("getentropy failed with errno {}", errno);
		}

		offset += count;
	}

	return {};
#endif
}

} // namespace CR
