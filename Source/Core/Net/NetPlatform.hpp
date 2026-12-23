// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#if CR_PLATFORM_WINDOWS
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <winsock2.h>
#	include <ws2tcpip.h>
#else
#	include <arpa/inet.h>
#	include <cerrno>
#	include <fcntl.h>
#	include <netdb.h>
#	include <netinet/in.h>
#	include <netinet/tcp.h>
#	include <poll.h>
#	include <sys/socket.h>
#	include <sys/uio.h>
#	include <unistd.h>
#endif

namespace CR {

bool InitializeNetPlatform();

int GetLastNetError();

#if CR_PLATFORM_MACOS

bool ConfigureNetSocket(int handle);
#endif

} // namespace CR
