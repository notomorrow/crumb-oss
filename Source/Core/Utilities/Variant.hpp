// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Hash.hpp>
#include <Core/Macros.hpp>
#include <Core/Utilities/Tuple.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace CR {

template <typename... Types>
class Variant final
{
	static_assert(sizeof...(Types) > 0, "A Variant needs at least one type");

	template <typename T>
	static constexpr int32 kIndexOf = static_cast<int32>(
		FindTypeElementIndex<std::remove_cvref_t<T>, Tuple<Types...>>::value);

	template <typename T>
	static constexpr bool kHolds = kIndexOf<T> >= 0;

public:
	static constexpr int32 kInvalidTypeIndex = -1;
	static constexpr size_t kTypeCount = sizeof...(Types);

	Variant() = default;

	template <typename T>
		requires kHolds<T>
	Variant(T&& value) noexcept
	{
		Construct<std::remove_cvref_t<T>>(std::forward<T>(value));
	}

	Variant(const Variant& other)
		requires(std::is_copy_constructible_v<Types> && ...)
	{
		other.VisitHeldValue([this]<class T>(const T& value) { this->template Construct<T>(value); });
	}

	Variant(Variant&& other) noexcept
		requires(std::is_move_constructible_v<Types> && ...)
	{
		other.VisitHeldValue([this]<class T>(T& value) { this->template Construct<T>(std::move(value)); });
	}

	Variant& operator=(const Variant& other)
		requires(std::is_copy_constructible_v<Types> && ...)
	{
		if (this == &other)
		{
			return *this;
		}

		if (mCurrentIndex == other.mCurrentIndex)
		{
			other.VisitHeldValue([this]<class T>(const T& value) { this->template AssignOrRebuild<T>(value); });
			return *this;
		}

		Reset();
		other.VisitHeldValue([this]<class T>(const T& value) { this->template Construct<T>(value); });

		return *this;
	}

	Variant& operator=(Variant&& other) noexcept
		requires(std::is_move_constructible_v<Types> && ...)
	{
		if (this == &other)
		{
			return *this;
		}

		if (mCurrentIndex == other.mCurrentIndex)
		{
			other.VisitHeldValue([this]<class T>(T& value) { this->template AssignOrRebuild<T>(std::move(value)); });
			return *this;
		}

		Reset();
		other.VisitHeldValue([this]<class T>(T& value) { this->template Construct<T>(std::move(value)); });

		return *this;
	}

	~Variant()
	{
		Reset();
	}

	CR_FORCEINLINE constexpr int32 GetTypeIndex() const
	{
		return mCurrentIndex;
	}

	CR_FORCEINLINE constexpr explicit operator bool() const
	{
		return IsValid();
	}

	template <typename T>
	CR_FORCEINLINE constexpr bool Is() const
	{
		return kHolds<T> && mCurrentIndex == kIndexOf<T>;
	}

	CR_FORCEINLINE constexpr bool IsValid() const
	{
		return mCurrentIndex != kInvalidTypeIndex;
	}

	CR_FORCEINLINE constexpr bool HasValue() const
	{
		return IsValid();
	}

	CR_FORCEINLINE void* GetPointer() &
	{
		return mStorage;
	}

	CR_FORCEINLINE const void* GetPointer() const&
	{
		return mStorage;
	}

	template <typename T>
	bool Get(T* out_value) const
	{
		CR_ASSERT(out_value != nullptr, "Variant::Get needs somewhere to write");

		if (!Is<T>())
		{
			return false;
		}

		*out_value = GetUnchecked<T>();

		return true;
	}

	template <typename T>
	T& Get() &
	{
		CR_ASSERT(Is<T>(), "Variant does not hold this type");
		return GetUnchecked<T>();
	}

	template <typename T>
	const T& Get() const&
	{
		CR_ASSERT(Is<T>(), "Variant does not hold this type");
		return GetUnchecked<T>();
	}

	template <typename T>
	T Get() &&
	{
		CR_ASSERT(Is<T>(), "Variant does not hold this type");
		return std::move(GetUnchecked<T>());
	}

	template <typename T>
	CR_FORCEINLINE T& GetUnchecked() &
	{
		return *std::launder(reinterpret_cast<T*>(mStorage));
	}

	template <typename T>
	CR_FORCEINLINE const T& GetUnchecked() const&
	{
		return *std::launder(reinterpret_cast<const T*>(mStorage));
	}

	template <typename T>
	CR_FORCEINLINE T GetUnchecked() &&
	{
		return std::move(*std::launder(reinterpret_cast<T*>(mStorage)));
	}

	template <typename T>
	T* TryGet() &
	{
		return Is<T>() ? &GetUnchecked<T>() : nullptr;
	}

	template <typename T>
	const T* TryGet() const&
	{
		return Is<T>() ? &GetUnchecked<T>() : nullptr;
	}

	template <typename T>
	T& TryGet(T& default_value) &
	{
		if (Is<T>())
		{
			return GetUnchecked<T>();
		}

		return default_value;
	}

	template <typename T>
	const T& TryGet(const T& default_value) const&
	{
		if (Is<T>())
		{
			return GetUnchecked<T>();
		}

		return default_value;
	}

	template <typename T>
		requires(!std::is_reference_v<T>)
	T TryGet(T&& default_value) const&
	{
		if (Is<T>())
		{
			return GetUnchecked<T>();
		}

		return std::move(default_value);
	}

	template <typename T>
		requires(!std::is_reference_v<T>)
	T TryGet(T&& default_value) &&
	{
		if (Is<T>())
		{
			return std::move(GetUnchecked<T>());
		}

		return std::move(default_value);
	}

	template <typename T>
	T TryGet(const T& default_value) &&
	{
		if (Is<T>())
		{
			return std::move(GetUnchecked<T>());
		}

		return default_value;
	}

	template <typename T>
		requires kHolds<T>
	std::remove_cvref_t<T>& Set(T&& value)
	{
		return Emplace<std::remove_cvref_t<T>>(std::forward<T>(value));
	}

	template <typename T, typename... Args>
	T& Emplace(Args&&... args)
	{
		static_assert(kIndexOf<T> >= 0, "Variant does not hold this type");

		if constexpr (std::is_move_constructible_v<T>)
		{
			if (IsValid())
			{
				T value(std::forward<Args>(args)...);
				Reset();

				return Construct<T>(std::move(value));
			}
		}

		Reset();

		return Construct<T>(std::forward<Args>(args)...);
	}

	void Reset()
	{
		VisitHeldValue([]<class T>(T& value) { std::destroy_at(&value); });
		mCurrentIndex = kInvalidTypeIndex;
	}

	bool operator==(const Variant& other) const
		requires(std::equality_comparable<Types> && ...)
	{
		if (mCurrentIndex != other.mCurrentIndex || !IsValid())
		{
			return false;
		}

		bool equal = false;

		VisitHeldValue([&]<class T>(const T& value) { equal = value == other.GetUnchecked<T>(); });

		return equal;
	}

	uint64 GetHash() const
		requires(IsHashable<Types> && ...)
	{
		uint64 hash = 0;

		VisitHeldValue([&hash]<class T>(const T& value) { hash = ComputeHash(value); });

		return hash;
	}

	template <typename Function>
	void Visit(Function&& function) &
	{
		VisitHeldValue(std::forward<Function>(function));
	}

	template <typename Function>
	void Visit(Function&& function) const&
	{
		VisitHeldValue(std::forward<Function>(function));
	}

	template <typename Function>
	void Visit(Function&& function) &&
	{
		VisitHeldValue([&function, this]<class T>(const T&) {
			function(std::move(*this).template GetUnchecked<std::remove_cvref_t<T>>());
		});
	}

private:
	template <typename T, typename... Args>
	T& Construct(Args&&... args)
	{
		T* value = std::construct_at(reinterpret_cast<T*>(mStorage), std::forward<Args>(args)...);
		mCurrentIndex = kIndexOf<T>;

		return *value;
	}

	template <typename T, typename Source>
	void AssignOrRebuild(Source&& source)
	{
		if constexpr (std::is_assignable_v<T&, Source&&>)
		{
			GetUnchecked<T>() = std::forward<Source>(source);
		}
		else
		{
			Emplace<T>(std::forward<Source>(source));
		}
	}

	template <typename Function>
	void VisitHeldValue(Function&& function)
	{
		VisitIfIndex<0, Types...>(function);
	}

	template <typename Function>
	void VisitHeldValue(Function&& function) const
	{
		const_cast<Variant*>(this)->VisitIfIndex<0, const Types...>(function);
	}

	template <int32 Index, typename First, typename... Rest, typename Function>
	void VisitIfIndex(Function& function)
	{
		if (mCurrentIndex == Index)
		{
			function(*std::launder(reinterpret_cast<First*>(mStorage)));
			return;
		}

		if constexpr (sizeof...(Rest) > 0)
		{
			VisitIfIndex<Index + 1, Rest...>(function);
		}
	}

	alignas(Types...) std::byte mStorage[std::max({sizeof(Types)...})];
	int32 mCurrentIndex = kInvalidTypeIndex;
};

template <typename T>
concept IsVariant = requires(T* variant) { []<typename... Types>(Variant<Types...>*) {
										   }(variant); };

template <typename VariantType, typename Function>
void Visit(VariantType&& variant, Function&& function)
{
	std::forward<VariantType>(variant).Visit(std::forward<Function>(function));
}

} // namespace CR
