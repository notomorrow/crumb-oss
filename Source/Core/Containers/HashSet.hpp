// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/HashTable.hpp>

#include <initializer_list>
#include <utility>

namespace CR {



template <typename T, IsContainerAllocator A = DynamicAllocator, EHashTablePolicy Policy = EHashTablePolicy::NodePooling>
class HashSet : public HashTable<T, &KeyBy_Identity<T>, A, Policy>
{
	using Base = HashTable<T, &KeyBy_Identity<T>, A, Policy>;

public:
	using ConstIterator = typename Base::ConstIterator;

	HashSet() = default;

	HashSet(std::initializer_list<T> elements)
	{
		Base::Reserve(elements.size());

		for (const T& element : elements)
		{
			Insert(element);
		}
	}

	ConstIterator begin() const
	{
		return Base::begin();
	}

	ConstIterator end() const
	{
		return Base::end();
	}

	
	ConstIterator Find(const T& key) const
	{
		return Base::FindIterator(key);
	}

	
	
	template <typename Key>
		requires HashesLike<T, Key>
	ConstIterator Find(const Key& key) const
	{
		return Base::FindIterator(ToLookupKey<T>(key));
	}

	
	template <typename Key>
		requires HashesLike<T, Key>
	ConstIterator FindAs(const Key& key) const
	{
		return Base::FindIterator(ToLookupKey<T>(key));
	}

	using Base::Erase;

	
	
	ConstIterator Erase(ConstIterator position)
	{
		return Base::Erase(position);
	}

	
	const T* TryGet(const T& key) const
	{
		return Base::TryGet(key);
	}

	
	const T& At(const T& key) const
	{
		return Base::At(key);
	}

	
	bool Set(const T& element)
	{
		return Base::Set(element).bInserted;
	}

	bool Set(T&& element)
	{
		return Base::Set(std::move(element)).bInserted;
	}

	
	template <typename... Args>
	bool Emplace(Args&&... args)
	{
		return Base::Emplace(std::forward<Args>(args)...).bInserted;
	}

	
	bool Insert(const T& element)
	{
		return Base::TryEmplaceWith(element, [&]() -> T { return element; }).bInserted;
	}

	bool Insert(T&& element)
	{
		return Base::TryEmplaceWith(element, [&]() -> T { return std::move(element); }).bInserted;
	}

	
	bool operator==(const HashSet& other) const
	{
		if (Base::Size() != other.Size())
		{
			return false;
		}

		for (const T& element : *this)
		{
			if (!other.Contains(element))
			{
				return false;
			}
		}

		return true;
	}
};

} // namespace CR
