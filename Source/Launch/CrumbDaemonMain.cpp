// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Launch/LaunchApplet.hpp>

#if CR_PLATFORM_WINDOWS
int wmain(int argc, wchar_t** argv)
{
	return CR::LaunchAppletWide(argc, argv);
}
#else
int main(int argc, char** argv)
{
	return CR::LaunchApplet(argc, argv);
}
#endif
