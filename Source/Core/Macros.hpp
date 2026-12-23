// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once


#define CR_CONCAT_INNER(left, right) left##right
#define CR_CONCAT(left, right) CR_CONCAT_INNER(left, right)

#if defined(_MSC_VER)
#	define CR_FORCEINLINE __forceinline
#else
#	define CR_FORCEINLINE inline __attribute__((always_inline))
#endif


#if defined(_MSC_VER)
#	define CR_NOINLINE __declspec(noinline)
#else
#	define CR_NOINLINE __attribute__((noinline))
#endif

#if defined(_MSC_VER) && defined(_M_X64)
#	define CR_VECTORCALL __vectorcall
#else
#	define CR_VECTORCALL
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#	define CR_BEGIN_ANONYMOUS_STRUCTS __pragma(warning(push)) __pragma(warning(disable : 4201))
#	define CR_END_ANONYMOUS_STRUCTS __pragma(warning(pop))
#else
#	define CR_BEGIN_ANONYMOUS_STRUCTS
#	define CR_END_ANONYMOUS_STRUCTS
#endif

#if defined(_MSC_VER)
#	define CR_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#	define CR_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif



#if defined(__clang__) || defined(__GNUC__)
#	define CR_MAY_ALIAS __attribute__((__may_alias__))
#else
#	define CR_MAY_ALIAS
#endif

#if defined(__has_builtin)
#	define CR_HAS_BUILTIN(name) __has_builtin(name)
#else
#	define CR_HAS_BUILTIN(name) 0
#endif
