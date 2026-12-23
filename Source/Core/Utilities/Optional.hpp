// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Hash.hpp>
#include <Core/Macros.hpp>
#include <Core/TypeTraits.hpp>

#include <concepts>
#include <memory>
#include <type_traits>
#include <utility>

namespace CR {

template <typename T>
class Optional
{
public:
	constexpr Optional() : mEmpty() {}

	constexpr Optional(T* pointer) : mEmpty()
	{
		if (pointer != nullptr)
		{
			Emplace(*pointer);
		}
	}

	template <typename Ty>
		requires(!std::is_same_v<std::remove_cvref_t<Ty>, Optional> && std::is_convertible_v<Ty, T>)
	constexpr Optional(Ty&& value) noexcept : mValue(std::forward<Ty>(value)), mbHasValue(true)
	{
	}

	template <typename Ty>
		requires(!std::is_same_v<std::remove_cvref_t<Ty>, Optional> && std::is_convertible_v<Ty, T>)
	constexpr Optional& operator=(Ty&& value) noexcept
	{
		if constexpr (std::is_same_v<std::remove_cvref_t<Ty>, T>)
		{
			Set(std::forward<Ty>(value));
		}
		else
		{
			Set(T(std::forward<Ty>(value)));
		}

		return *this;
	}

	constexpr Optional(const Optional& other)
		requires std::is_trivially_copy_constructible_v<T>
	= default;

	constexpr Optional(const Optional& other) : mEmpty()
	{
		if (other.mbHasValue)
		{
			Emplace(other.mValue);
		}
	}

	constexpr Optional(Optional&& other) noexcept : mEmpty()
	{
		if (other.mbHasValue)
		{
			Emplace(std::move(other.mValue));
			other.Unset();
		}
	}

	constexpr Optional& operator=(const Optional& other)
	{
		if (this == &other)
		{
			return *this;
		}

		if (other.mbHasValue)
		{
			Set(other.mValue);
		}
		else
		{
			Unset();
		}

		return *this;
	}

	constexpr Optional& operator=(Optional&& other) noexcept
	{
		if (this == &other)
		{
			return *this;
		}

		if (other.mbHasValue)
		{
			Set(std::move(other.mValue));
			other.Unset();
		}
		else
		{
			Unset();
		}

		return *this;
	}

	constexpr ~Optional()
		requires std::is_trivially_destructible_v<T>
	= default;

	constexpr ~Optional()
	{
		Unset();
	}

	CR_FORCEINLINE constexpr explicit operator bool() const
	{
		return mbHasValue;
	}

	CR_FORCEINLINE constexpr bool HasValue() const
	{
		return mbHasValue;
	}

	CR_FORCEINLINE constexpr bool Any() const
	{
		return mbHasValue;
	}

	CR_FORCEINLINE constexpr bool Empty() const
	{
		return !mbHasValue;
	}

	CR_FORCEINLINE constexpr T* TryGet()
	{
		return mbHasValue ? &mValue : nullptr;
	}

	CR_FORCEINLINE constexpr const T* TryGet() const
	{
		return mbHasValue ? &mValue : nullptr;
	}

	CR_FORCEINLINE constexpr T& Get() &
	{
		CR_ASSERT(mbHasValue, "Optional has no value");
		return mValue;
	}

	CR_FORCEINLINE constexpr const T& Get() const&
	{
		CR_ASSERT(mbHasValue, "Optional has no value");
		return mValue;
	}

	CR_FORCEINLINE constexpr T Get() &&
	{
		CR_ASSERT(mbHasValue, "Optional has no value");
		return std::move(mValue);
	}

	CR_FORCEINLINE constexpr T& GetUnchecked() &
	{
		return mValue;
	}

	CR_FORCEINLINE constexpr const T& GetUnchecked() const&
	{
		return mValue;
	}

	CR_FORCEINLINE constexpr T GetUnchecked() &&
	{
		return std::move(mValue);
	}

	CR_FORCEINLINE constexpr const T& GetOr(const T& default_value) const&
	{
		if (mbHasValue)
		{
			return mValue;
		}

		return default_value;
	}

	constexpr T GetOr(T&& default_value) const&
	{
		if (mbHasValue)
		{
			return mValue;
		}

		return std::move(default_value);
	}

	constexpr T GetOr(const T& default_value) &&
	{
		if (mbHasValue)
		{
			return std::move(mValue);
		}

		return default_value;
	}

	constexpr T GetOr(T&& default_value) &&
	{
		if (mbHasValue)
		{
			return std::move(mValue);
		}

		return std::move(default_value);
	}

	template <typename Function>
		requires(!std::is_convertible_v<Function, const T&> && std::is_invocable_r_v<T, Function>)
	constexpr T GetOr(Function&& make_default) const&
	{
		if (mbHasValue)
		{
			return mValue;
		}

		return std::forward<Function>(make_default)();
	}

	template <typename Function>
		requires(!std::is_convertible_v<Function, const T&> && std::is_invocable_r_v<T, Function>)
	constexpr T GetOr(Function&& make_default) &&
	{
		if (mbHasValue)
		{
			return std::move(mValue);
		}

		return std::forward<Function>(make_default)();
	}

	constexpr void Set(const T& value)
	{
		Emplace(value);
	}

	constexpr void Set(T&& value)
	{
		Emplace(std::move(value));
	}

	template <typename... Args>
	constexpr T& Emplace(Args&&... args)
	{
		if constexpr (std::is_move_constructible_v<T>)
		{
			if (mbHasValue)
			{
				T value(std::forward<Args>(args)...);

				Unset();
				std::construct_at(&mValue, std::move(value));
				mbHasValue = true;

				return mValue;
			}
		}

		Unset();
		std::construct_at(&mValue, std::forward<Args>(args)...);
		mbHasValue = true;

		return mValue;
	}

	constexpr void Unset()
	{
		if (mbHasValue)
		{
			std::destroy_at(&mValue);
			mbHasValue = false;
		}
	}

	CR_FORCEINLINE constexpr T* operator->()
	{
		return &Get();
	}

	CR_FORCEINLINE constexpr const T* operator->() const
	{
		return &Get();
	}

	CR_FORCEINLINE constexpr T& operator*()
	{
		return Get();
	}

	CR_FORCEINLINE constexpr const T& operator*() const
	{
		return Get();
	}

	constexpr bool operator==(const Optional& other) const
		requires std::equality_comparable<T>
	{
		if (mbHasValue != other.mbHasValue)
		{
			return false;
		}

		return !mbHasValue || mValue == other.mValue;
	}

	constexpr bool operator==(const T& value) const
		requires std::equality_comparable<T>
	{
		return mbHasValue && mValue == value;
	}

	uint64 GetHash() const
		requires IsHashable<T>
	{
		if (!mbHasValue)
		{
			return 0;
		}

		return ComputeHash(mValue);
	}

private:
	union
	{
		char mEmpty;
		T mValue;
	};

	bool mbHasValue = false;
};

template <typename T>
class Optional<T&>
{
public:
	constexpr Optional() = default;

	constexpr Optional(T* pointer) : mpValue(pointer) {}

	constexpr Optional(T& value) : mpValue(&value) {}

	constexpr Optional(const Optional& other) = default;

	constexpr Optional(Optional&& other) noexcept : mpValue(std::exchange(other.mpValue, nullptr)) {}

	constexpr Optional& operator=(const Optional& other) = default;

	constexpr Optional& operator=(Optional&& other) noexcept
	{
		if (this != &other)
		{
			mpValue = std::exchange(other.mpValue, nullptr);
		}

		return *this;
	}

	constexpr Optional& operator=(T& value)
	{
		mpValue = &value;
		return *this;
	}

	CR_FORCEINLINE constexpr explicit operator bool() const
	{
		return mpValue != nullptr;
	}

	CR_FORCEINLINE constexpr bool HasValue() const
	{
		return mpValue != nullptr;
	}

	CR_FORCEINLINE constexpr bool Any() const
	{
		return mpValue != nullptr;
	}

	CR_FORCEINLINE constexpr bool Empty() const
	{
		return mpValue == nullptr;
	}

	CR_FORCEINLINE constexpr T* TryGet()
	{
		return mpValue;
	}

	CR_FORCEINLINE constexpr const T* TryGet() const
	{
		return mpValue;
	}

	CR_FORCEINLINE constexpr T& Get()
	{
		CR_ASSERT(mpValue != nullptr, "Optional has no value");
		return *mpValue;
	}

	CR_FORCEINLINE constexpr const T& Get() const
	{
		CR_ASSERT(mpValue != nullptr, "Optional has no value");
		return *mpValue;
	}

	CR_FORCEINLINE constexpr T& GetOr(T& default_value)
	{
		if (mpValue != nullptr)
		{
			return *mpValue;
		}

		return default_value;
	}

	CR_FORCEINLINE constexpr const T& GetOr(const T& default_value) const
	{
		if (mpValue != nullptr)
		{
			return *mpValue;
		}

		return default_value;
	}

	constexpr std::remove_cv_t<T> GetOr(std::remove_cv_t<T>&& default_value) const&
	{
		if (mpValue != nullptr)
		{
			return *mpValue;
		}

		return std::move(default_value);
	}

	constexpr std::remove_cv_t<T> GetOr(std::remove_cv_t<T>&& default_value) &&
	{
		if (mpValue != nullptr)
		{
			return std::move(*mpValue);
		}

		return std::move(default_value);
	}

	template <typename Function>
		requires(!std::is_convertible_v<Function, const T&> && std::is_invocable_r_v<std::remove_cv_t<T>, Function>)
	constexpr std::remove_cv_t<T> GetOr(Function&& make_default) const
	{
		if (mpValue != nullptr)
		{
			return *mpValue;
		}

		return std::forward<Function>(make_default)();
	}

	CR_FORCEINLINE constexpr void Set(T& value)
	{
		mpValue = &value;
	}

	CR_FORCEINLINE constexpr void Emplace(T& value)
	{
		mpValue = &value;
	}

	CR_FORCEINLINE constexpr void Unset()
	{
		mpValue = nullptr;
	}

	CR_FORCEINLINE constexpr T* operator->()
	{
		return &Get();
	}

	CR_FORCEINLINE constexpr const T* operator->() const
	{
		return &Get();
	}

	CR_FORCEINLINE constexpr T& operator*()
	{
		return Get();
	}

	CR_FORCEINLINE constexpr const T& operator*() const
	{
		return Get();
	}

	constexpr bool operator==(const Optional& other) const
	{
		return mpValue == other.mpValue;
	}

	constexpr bool operator==(const T& value) const
		requires std::equality_comparable<T>
	{
		return mpValue != nullptr && *mpValue == value;
	}

	uint64 GetHash() const
		requires IsHashable<std::remove_cv_t<T>>
	{
		if (mpValue == nullptr)
		{
			return 0;
		}

		return ComputeHash(*mpValue);
	}

private:
	T* mpValue = nullptr;
};

template <typename T>
inline constexpr bool kIsCopyable<Optional<T>> = kIsCopyable<T>;

} // namespace CR
