// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Net/NetPlatform.hpp>

#if CR_PLATFORM_WINDOWS
#	pragma comment(lib, "ws2_32.lib")
#endif

namespace CR {

bool InitializeNetPlatform()
{
#if CR_PLATFORM_WINDOWS
	static const bool sInitialized = []() {
		WSADATA data;

		return WSAStartup(MAKEWORD(2, 2), &data) == 0;
	}();

	return sInitialized;
#else
	return true;
#endif
}

int GetLastNetError()
{
#if CR_PLATFORM_WINDOWS
	return WSAGetLastError();
#else
	return errno;
#endif
}

#if CR_PLATFORM_MACOS
bool ConfigureNetSocket(int handle)
{
	const int descriptor_flags = fcntl(handle, F_GETFD);
	const int no_sigpipe = 1;

	return descriptor_flags != -1 && fcntl(handle, F_SETFD, descriptor_flags | FD_CLOEXEC) == 0 && setsockopt(handle, SOL_SOCKET, SO_NOSIGPIPE, &no_sigpipe, sizeof(no_sigpipe)) == 0;
}
#endif

} // namespace CR
