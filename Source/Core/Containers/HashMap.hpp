// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/HashTable.hpp>

#include <initializer_list>
#include <utility>

namespace CR {



template <typename K, typename V>
struct MapEntry
{
	K Key;
	V Value;

	bool operator==(const MapEntry& other) const = default;
};



template <
	typename K,
	typename V,
	IsContainerAllocator A = DynamicAllocator,
	EHashTablePolicy Policy = EHashTablePolicy::NodePooling>
class HashMap : public HashTable<MapEntry<const K, V>, &MapEntry<const K, V>::Key, A, Policy>
{
	using Base = HashTable<MapEntry<const K, V>, &MapEntry<const K, V>::Key, A, Policy>;

public:
	using Entry = MapEntry<const K, V>;

	HashMap() = default;

	HashMap(std::initializer_list<MapEntry<K, V>> entries)
	{
		Base::Reserve(entries.size());

		for (const MapEntry<K, V>& entry : entries)
		{
			Set(entry.Key, entry.Value);
		}
	}

	using Iterator = typename Base::Iterator;
	using ConstIterator = typename Base::ConstIterator;

	
	Iterator Find(const K& key)
	{
		return Base::FindIterator(key);
	}

	ConstIterator Find(const K& key) const
	{
		return Base::FindIterator(key);
	}

	
	
	template <typename Key>
		requires HashesLike<K, Key>
	Iterator Find(const Key& key)
	{
		return Base::FindIterator(ToLookupKey<K>(key));
	}

	template <typename Key>
		requires HashesLike<K, Key>
	ConstIterator Find(const Key& key) const
	{
		return Base::FindIterator(ToLookupKey<K>(key));
	}

	
	template <typename Key>
		requires HashesLike<K, Key>
	Iterator FindAs(const Key& key)
	{
		return Base::FindIterator(ToLookupKey<K>(key));
	}

	template <typename Key>
		requires HashesLike<K, Key>
	ConstIterator FindAs(const Key& key) const
	{
		return Base::FindIterator(ToLookupKey<K>(key));
	}

	
	V& At(const K& key)
	{
		return CheckedValue(FindLookup(key));
	}

	const V& At(const K& key) const
	{
		return CheckedValue(FindLookup(key));
	}

	template <typename Key>
		requires HashesLike<K, Key>
	V& At(const Key& key)
	{
		return CheckedValue(FindLookup(ToLookupKey<K>(key)));
	}

	template <typename Key>
		requires HashesLike<K, Key>
	const V& At(const Key& key) const
	{
		return CheckedValue(FindLookup(ToLookupKey<K>(key)));
	}

	
	V& operator[](const K& key)
	{
		return *TryEmplace(key).pItem;
	}

	
	bool Insert(const K& key, const V& value)
	{
		return TryEmplace(key, value).bInserted;
	}

	bool Insert(const K& key, V&& value)
	{
		return TryEmplace(key, std::move(value)).bInserted;
	}

	
	V& Set(const K& key, const V& value)
	{
		InsertResult<V> result = TryEmplace(key, value);

		if (!result.bInserted)
		{
			*result.pItem = value;
		}

		return *result.pItem;
	}

	V& Set(const K& key, V&& value)
	{
		InsertResult<V> result = TryEmplace(key, std::move(value));

		if (!result.bInserted)
		{
			*result.pItem = std::move(value);
		}

		return *result.pItem;
	}

	
	
	template <typename... Args>
		requires std::is_constructible_v<V, Args...>
	InsertResult<V> TryEmplace(const K& key, Args&&... args)
	{
		InsertResult<Entry> result = Base::TryEmplaceWith(key, [&]() -> Entry {
			return Entry{key, V(std::forward<Args>(args)...)};
		});

		return {&result.pItem->Value, result.bInserted};
	}

	
	bool operator==(const HashMap& other) const
	{
		if (Base::Size() != other.Size())
		{
			return false;
		}

		for (const Entry& entry : *this)
		{
			const ConstIterator found = other.Find(entry.Key);

			if (found == other.end() || !(found->Value == entry.Value))
			{
				return false;
			}
		}

		return true;
	}

private:
	template <typename Lookup>
	V* FindLookup(const Lookup& lookup) const
	{
		Entry* entry = Base::FindItem(lookup);

		if (entry == nullptr)
		{
			return nullptr;
		}

		return &entry->Value;
	}

	CR_FORCEINLINE static V& CheckedValue(V* value)
	{
		CR_ASSERT(value != nullptr, "HashMap has no entry for the key");
		return *value;
	}
};

} // namespace CR
