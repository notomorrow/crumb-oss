// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>

namespace CR {

enum class ELockMode
{
	Exclusive,
	Shared
};

template <typename Lock>
concept HasOwnLockCalls = requires(Lock& lock) {
	lock.LockWriter();
	lock.UnlockWriter();
	lock.LockReader();
	lock.UnlockReader();
};

template <ELockMode Mode, typename Lock>
class LockGuard
{
public:
	LockGuard() = default;

	CR_FORCEINLINE explicit LockGuard(Lock& lock, bool enabled = true)
	{
		if (enabled)
		{
			mpLock = &lock;
			Acquire(lock);
		}
	}

	CR_FORCEINLINE ~LockGuard()
	{
		Reset();
	}

	LockGuard(const LockGuard&) = delete;
	LockGuard& operator=(const LockGuard&) = delete;

	LockGuard(LockGuard&& other) noexcept : mpLock(other.mpLock)
	{
		other.mpLock = nullptr;
	}

	LockGuard& operator=(LockGuard&& other) noexcept
	{
		if (this != &other)
		{
			Reset();
			mpLock = other.mpLock;
			other.mpLock = nullptr;
		}

		return *this;
	}

	CR_FORCEINLINE explicit operator bool() const
	{
		return mpLock != nullptr;
	}

	CR_FORCEINLINE bool operator!() const
	{
		return mpLock == nullptr;
	}

	CR_FORCEINLINE Lock* GetLock() const
	{
		return mpLock;
	}

	CR_FORCEINLINE void Reset()
	{
		if (mpLock != nullptr)
		{
			Release(*mpLock);
			mpLock = nullptr;
		}
	}

	void Reset(Lock& lock)
	{
		if (mpLock == &lock)
		{
			return;
		}

		Reset();
		mpLock = &lock;
		Acquire(lock);
	}

private:
	CR_FORCEINLINE static void Acquire(Lock& lock)
	{
		if constexpr (HasOwnLockCalls<Lock>)
		{
			if constexpr (Mode == ELockMode::Shared)
			{
				lock.LockReader();
			}
			else
			{
				lock.LockWriter();
			}
		}
		else
		{
			if constexpr (Mode == ELockMode::Shared)
			{
				lock.lock_shared();
			}
			else
			{
				lock.lock();
			}
		}
	}

	CR_FORCEINLINE static void Release(Lock& lock)
	{
		if constexpr (HasOwnLockCalls<Lock>)
		{
			if constexpr (Mode == ELockMode::Shared)
			{
				lock.UnlockReader();
			}
			else
			{
				lock.UnlockWriter();
			}
		}
		else
		{
			if constexpr (Mode == ELockMode::Shared)
			{
				lock.unlock_shared();
			}
			else
			{
				lock.unlock();
			}
		}
	}

	Lock* mpLock = nullptr;
};

template <typename Lock>
using UniqueLock = LockGuard<ELockMode::Exclusive, Lock>;

template <typename Lock>
using SharedLock = LockGuard<ELockMode::Shared, Lock>;

} // namespace CR
