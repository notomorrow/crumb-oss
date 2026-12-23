// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/Allocator.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Types.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace CR {

template <typename Signature, IsStatelessAllocator A = DynamicAllocator>
class Function;

template <typename Signature>
class FunctionRef;

template <typename T>
concept IsFunction = requires(T* function) {
	[]<typename Signature, typename A>(Function<Signature, A>*) {
	}(function);
};

template <typename F, typename R, typename... Args>
concept IsInvocableAs = std::is_invocable_r_v<R, F, Args...> &&
                        !(std::is_reference_v<R> && !std::is_reference_v<std::invoke_result_t<F, Args...>>);

template <typename R, typename... Args, IsStatelessAllocator A>
class Function<R(Args...), A>
{
public:
	static constexpr size_t kInlineBytes = 64;

	static constexpr size_t kInlineAlignment = std::max<size_t>(alignof(std::max_align_t), 16);

	Function() = default;

	Function(std::nullptr_t) {}

	template <typename F>
		requires(
			!std::is_same_v<std::decay_t<F>, Function> &&
			!std::is_member_pointer_v<std::decay_t<F>> &&
			IsInvocableAs<std::decay_t<F>&, R, Args...> &&
			std::is_constructible_v<std::decay_t<F>, F>)
	Function(F&& callable)
	{
		using Callable = std::decay_t<F>;

		if constexpr (std::is_pointer_v<Callable>)
		{
			if (callable == nullptr)
			{
				return;
			}
		}
		else if constexpr (IsFunction<Callable>)
		{
			if (!callable)
			{
				return;
			}
		}

		if constexpr (kFitsInline<Callable>)
		{
			::new (static_cast<void*>(mStorage)) Callable(std::forward<F>(callable));
		}
		else
		{
			A allocator;
			::new (static_cast<void*>(mStorage)) Callable*(New<Callable>(allocator, std::forward<F>(callable)));
		}

		mpInvoke = &Invoke<Callable>;
		mpManage = &Manage<Callable>;
	}

	Function(const Function&) = delete;
	Function& operator=(const Function&) = delete;

	Function(Function&& other) noexcept
	{
		MoveFrom(other);
	}

	Function& operator=(Function&& other) noexcept
	{
		if (this != &other)
		{
			Reset();
			MoveFrom(other);
		}

		return *this;
	}

	~Function()
	{
		Reset();
	}

	CR_FORCEINLINE R operator()(Args... args) const
	{
		CR_ASSERT(mpInvoke != nullptr, "Called an empty Function");

		return mpInvoke(mStorage, std::forward<Args>(args)...);
	}

	CR_FORCEINLINE explicit operator bool() const
	{
		return mpInvoke != nullptr;
	}

	CR_FORCEINLINE bool IsValid() const
	{
		return mpInvoke != nullptr;
	}

	void Reset()
	{
		if (mpManage != nullptr)
		{
			mpManage(EOperation::Destroy, mStorage, nullptr);
		}

		mpInvoke = nullptr;
		mpManage = nullptr;
	}

private:
	enum class EOperation
	{
		Move,
		Destroy
	};

	using InvokeFn = R (*)(void* storage, Args... args);
	using ManageFn = void (*)(EOperation operation, void* from, void* to);

	template <typename Callable>
	static constexpr bool kFitsInline = sizeof(Callable) <= kInlineBytes &&
	                                    alignof(Callable) <= kInlineAlignment &&
	                                    std::is_nothrow_move_constructible_v<Callable>;

	template <typename Callable>
	static Callable* GetCallable(void* storage)
	{
		if constexpr (kFitsInline<Callable>)
		{
			return std::launder(static_cast<Callable*>(storage));
		}
		else
		{
			return *std::launder(static_cast<Callable**>(storage));
		}
	}

	template <typename Callable>
	static R Invoke(void* storage, Args... args)
	{
		Callable& callable = *GetCallable<Callable>(storage);

		if constexpr (std::is_void_v<R>)
		{
			callable(std::forward<Args>(args)...);
		}
		else
		{
			return callable(std::forward<Args>(args)...);
		}
	}

	template <typename Callable>
	static void Manage(EOperation operation, void* from, void* to)
	{
		if (operation == EOperation::Move)
		{
			if constexpr (kFitsInline<Callable>)
			{
				Callable* source = GetCallable<Callable>(from);
				::new (to) Callable(std::move(*source));
				source->~Callable();
			}
			else
			{
				::new (to) Callable*(GetCallable<Callable>(from));
			}

			return;
		}

		if constexpr (kFitsInline<Callable>)
		{
			GetCallable<Callable>(from)->~Callable();
		}
		else
		{
			A allocator;
			Delete(allocator, GetCallable<Callable>(from));
		}
	}

	void MoveFrom(Function& other) noexcept
	{
		if (other.mpManage == nullptr)
		{
			return;
		}

		other.mpManage(EOperation::Move, other.mStorage, mStorage);
		mpInvoke = std::exchange(other.mpInvoke, nullptr);
		mpManage = std::exchange(other.mpManage, nullptr);
	}

	InvokeFn mpInvoke = nullptr;
	ManageFn mpManage = nullptr;
	alignas(kInlineAlignment) mutable std::byte mStorage[kInlineBytes];
};

template <typename R, typename... Args>
class FunctionRef<R(Args...)>
{
public:
	FunctionRef() = default;

	FunctionRef(std::nullptr_t) {}

	template <typename F>
		requires(
			!std::is_same_v<std::remove_cvref_t<F>, FunctionRef> &&
			!std::is_member_pointer_v<std::decay_t<F>> &&
			IsInvocableAs<std::remove_reference_t<F>&, R, Args...>)
	FunctionRef(F&& callable)
	{
		using Decayed = std::decay_t<F>;

		if constexpr (std::is_pointer_v<Decayed> && std::is_function_v<std::remove_pointer_t<Decayed>>)
		{
			if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			{
				if (callable == nullptr)
				{
					return;
				}
			}

			mpObject = reinterpret_cast<void*>(static_cast<Decayed>(callable));
			mpInvoke = &InvokeFunction<Decayed>;
		}
		else
		{
			using Callable = std::remove_reference_t<F>;

			mpObject = const_cast<void*>(static_cast<const volatile void*>(std::addressof(callable)));
			mpInvoke = &InvokeObject<Callable>;
		}
	}

	CR_FORCEINLINE R operator()(Args... args) const
	{
		CR_ASSERT(mpInvoke != nullptr, "Called an empty FunctionRef");

		return mpInvoke(mpObject, std::forward<Args>(args)...);
	}

	CR_FORCEINLINE explicit operator bool() const
	{
		return mpInvoke != nullptr;
	}

	CR_FORCEINLINE bool IsValid() const
	{
		return mpInvoke != nullptr;
	}

private:
	using InvokeFn = R (*)(void* object, Args... args);

	template <typename Callable>
	static R InvokeObject(void* object, Args... args)
	{
		if constexpr (std::is_void_v<R>)
		{
			(*static_cast<Callable*>(object))(std::forward<Args>(args)...);
		}
		else
		{
			return (*static_cast<Callable*>(object))(std::forward<Args>(args)...);
		}
	}

	template <typename FunctionPointer>
	static R InvokeFunction(void* object, Args... args)
	{
		if constexpr (std::is_void_v<R>)
		{
			reinterpret_cast<FunctionPointer>(object)(std::forward<Args>(args)...);
		}
		else
		{
			return reinterpret_cast<FunctionPointer>(object)(std::forward<Args>(args)...);
		}
	}

	void* mpObject = nullptr;
	InvokeFn mpInvoke = nullptr;
};

} // namespace CR
