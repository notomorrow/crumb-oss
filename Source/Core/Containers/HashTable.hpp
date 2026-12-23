// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Bits.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/IteratorSentinel.hpp>
#include <Core/FunctionWrapper.hpp>
#include <Core/Hash.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/TypeTraits.hpp>

#include <algorithm>
#include <iterator>
#include <new>
#include <type_traits>
#include <utility>

namespace CR {

enum class EHashTablePolicy
{
	NodePooling,

	NotPooled
};

template <typename T>
struct InsertResult
{
	T* pItem = nullptr;
	bool bInserted = false;
};

template <
	typename Value,
	auto KeyBy,
	IsContainerAllocator A = DynamicAllocator,
	EHashTablePolicy Policy = EHashTablePolicy::NodePooling>
class HashTable
{
	struct Node;

public:
	static constexpr FunctionWrapper<decltype(KeyBy)> kKeyByFn{KeyBy};

	using KeyType = std::remove_cvref_t<decltype(kKeyByFn(std::declval<const Value&>()))>;
	using ValueType = Value;

	static_assert(IsHashable<KeyType>, "Hash table keys need a Hasher");

	template <bool bConst>
	class IteratorBase
	{
	public:
		using iterator_category = std::forward_iterator_tag;
		using value_type = Value;
		using difference_type = std::ptrdiff_t;
		using pointer = std::conditional_t<bConst, const Value*, Value*>;
		using reference = std::conditional_t<bConst, const Value&, Value&>;

		IteratorBase() = default;

		IteratorBase(std::conditional_t<bConst, const HashTable*, HashTable*> table, size_t bucket)
			: mpTable(table), mBucket(bucket)
		{
#if CR_ASSERTS
			mSentinelVersion = table->mIteratorSentinel.Version;
#endif
			SkipEmptyBuckets();
		}

		IteratorBase(std::conditional_t<bConst, const HashTable*, HashTable*> table, size_t bucket, Node* node)
			: mpTable(table), mBucket(bucket), mpNode(node)
		{
#if CR_ASSERTS
			mSentinelVersion = table->mIteratorSentinel.Version;
#endif
		}

		operator IteratorBase<true>() const
			requires(!bConst)
		{
			IteratorBase<true> result;
			result.mpTable = mpTable;
			result.mBucket = mBucket;
			result.mpNode = mpNode;
#if CR_ASSERTS
			result.mSentinelVersion = mSentinelVersion;
#endif

			return result;
		}

		reference operator*() const
		{
			CheckDereference();
			return mpNode->Item;
		}

		pointer operator->() const
		{
			CheckDereference();
			return &mpNode->Item;
		}

		IteratorBase& operator++()
		{
			mpNode = mpNode->pNext;

			if (mpNode == nullptr)
			{
				++mBucket;
				SkipEmptyBuckets();
			}

			return *this;
		}

		IteratorBase operator++(int)
		{
			IteratorBase previous = *this;
			++*this;

			return previous;
		}

		friend bool operator==(const IteratorBase& left, const IteratorBase& right)
		{
			return left.mpNode == right.mpNode;
		}

#if CR_ASSERTS

		bool IsStale() const
		{
			return mpTable != nullptr && mpTable->mIteratorSentinel.Version != mSentinelVersion;
		}
#endif

	private:
		friend class HashTable;

		template <bool>
		friend class IteratorBase;

		void SkipEmptyBuckets()
		{
			const size_t bucket_count = mpTable->mBuckets.Size();

			while (mpNode == nullptr && mBucket < bucket_count)
			{
				mpNode = mpTable->mBuckets[mBucket];

				if (mpNode == nullptr)
				{
					++mBucket;
				}
			}
		}

		void CheckDereference() const
		{
			CR_ASSERT(mpNode != nullptr, "Dereferencing an end iterator");
#if CR_ASSERTS
			CR_ASSERT(!IsStale(), "Hash table iterator used after the table changed");
#endif
		}

		std::conditional_t<bConst, const HashTable*, HashTable*> mpTable = nullptr;
		size_t mBucket = 0;
		Node* mpNode = nullptr;
#if CR_ASSERTS
		uint32 mSentinelVersion = 0;
#endif
	};

	using Iterator = IteratorBase<false>;
	using ConstIterator = IteratorBase<true>;

	HashTable() = default;

	HashTable(const HashTable& other) : mAllocator(other.mAllocator)
	{
		CopyFrom(other);
	}

	HashTable(HashTable&& other) noexcept : mAllocator(other.mAllocator)
	{
		TakeFrom(other);
	}

	HashTable& operator=(const HashTable& other)
	{
		if (this == &other)
		{
			return *this;
		}

		Clear();
		CopyFrom(other);

		return *this;
	}

	HashTable& operator=(HashTable&& other) noexcept
	{
		if (this == &other)
		{
			return *this;
		}

		ReleaseEverything();
		TakeFrom(other);

		return *this;
	}

	~HashTable()
	{
		ReleaseEverything();
	}

	CR_FORCEINLINE size_t Size() const
	{
		return mSize;
	}

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mSize == 0;
	}

	CR_FORCEINLINE size_t BucketCount() const
	{
		return mBuckets.Size();
	}

	Iterator begin()
	{
		return Iterator(this, 0);
	}

	Iterator end()
	{
		return Iterator(this, mBuckets.Size());
	}

	ConstIterator begin() const
	{
		return ConstIterator(this, 0);
	}

	ConstIterator end() const
	{
		return ConstIterator(this, mBuckets.Size());
	}

	void Reserve(size_t count)
	{
		if (count <= MaxSizeFor(mBuckets.Size()))
		{
			return;
		}

		size_t bucket_count = std::max<size_t>(kMinBuckets, mBuckets.Size());

		while (MaxSizeFor(bucket_count) < count)
		{
			bucket_count *= 2;
		}

		Rehash(bucket_count);
	}

	void Clear()
	{
		if (mSize == 0)
		{
			return;
		}

		for (Node*& head : mBuckets)
		{
			Node* node = head;

			while (node != nullptr)
			{
				Node* next = node->pNext;
				ReleaseNode(node);
				node = next;
			}

			head = nullptr;
		}

		mSize = 0;
		mIteratorSentinel.Invalidate();
	}

	bool Contains(const KeyType& key) const
	{
		return FindNode(key) != nullptr;
	}

	template <typename Key>
		requires HashesLike<KeyType, Key>
	bool Contains(const Key& key) const
	{
		return FindNode(ToLookupKey<KeyType>(key)) != nullptr;
	}

	bool Erase(const KeyType& key)
	{
		return EraseLookup(key);
	}

	Iterator Erase(ConstIterator position)
	{
		CR_ASSERT(position.mpTable == this, "Erasing an iterator that belongs to another hash table");

		if (position.mpNode == nullptr)
		{
			return end();
		}

#if CR_ASSERTS
		CR_ASSERT(!position.IsStale(), "Erasing through an iterator made before the table changed");
#endif

		const size_t bucket = position.mBucket;
		Node** link = &mBuckets[bucket];

		while (*link != position.mpNode)
		{
			CR_ASSERT(*link != nullptr, "The iterator's element is not in its bucket");
			link = &(*link)->pNext;
		}

		Node* next = position.mpNode->pNext;
		UnlinkNode(link);

		if (next != nullptr)
		{
			return Iterator(this, bucket, next);
		}

		return Iterator(this, bucket + 1);
	}

	template <typename Key>
		requires HashesLike<KeyType, Key>
	bool Erase(const Key& key)
	{
		return EraseLookup(ToLookupKey<KeyType>(key));
	}

	template <typename Predicate>
	size_t RemoveIf(Predicate&& predicate)
	{
		const FunctionWrapper<NormalizedType<Predicate>> function{std::forward<Predicate>(predicate)};
		size_t removed = 0;

		for (Node*& head : mBuckets)
		{
			Node** link = &head;

			while (*link != nullptr)
			{
				Node* node = *link;

				if (function(static_cast<const Value&>(node->Item)))
				{
					*link = node->pNext;
					ReleaseNode(node);
					++removed;
				}
				else
				{
					link = &node->pNext;
				}
			}
		}

		if (removed != 0)
		{
			mSize -= removed;
			mIteratorSentinel.Invalidate();
		}

		return removed;
	}

	Iterator Find(const KeyType& key)
	{
		return FindIterator(key);
	}

	ConstIterator Find(const KeyType& key) const
	{
		return FindIterator(key);
	}

	template <typename Key>
		requires HashesLike<KeyType, Key>
	Iterator Find(const Key& key)
	{
		return FindIterator(ToLookupKey<KeyType>(key));
	}

	template <typename Key>
		requires HashesLike<KeyType, Key>
	ConstIterator Find(const Key& key) const
	{
		return FindIterator(ToLookupKey<KeyType>(key));
	}

	template <typename Key>
		requires HashesLike<KeyType, Key>
	Iterator FindAs(const Key& key)
	{
		return FindIterator(ToLookupKey<KeyType>(key));
	}

	template <typename Key>
		requires HashesLike<KeyType, Key>
	ConstIterator FindAs(const Key& key) const
	{
		return FindIterator(ToLookupKey<KeyType>(key));
	}

	Value* TryGet(const KeyType& key)
	{
		return FindItem(key);
	}

	const Value* TryGet(const KeyType& key) const
	{
		return FindItem(key);
	}

	Value& At(const KeyType& key)
	{
		Value* item = FindItem(key);
		CR_ASSERT(item != nullptr, "HashTable has no element for the key");

		return *item;
	}

	const Value& At(const KeyType& key) const
	{
		const Value* item = FindItem(key);
		CR_ASSERT(item != nullptr, "HashTable has no element for the key");

		return *item;
	}

	InsertResult<Value> Insert(const Value& value)
	{
		return TryEmplaceWith(kKeyByFn(value), [&]() -> Value { return value; });
	}

	InsertResult<Value> Insert(Value&& value)
	{
		return TryEmplaceWith(kKeyByFn(value), [&]() -> Value { return std::move(value); });
	}

	InsertResult<Value> Set(const Value& value)
	{
		InsertResult<Value> result = Insert(value);

		if (!result.bInserted)
		{
			*result.pItem = value;
		}

		return result;
	}

	InsertResult<Value> Set(Value&& value)
	{
		Value* item = FindItem(kKeyByFn(value));

		if (item != nullptr)
		{
			*item = std::move(value);

			return {item, false};
		}

		return Insert(std::move(value));
	}

	template <typename... Args>
	InsertResult<Value> Emplace(Args&&... args)
	{
		return Insert(Value(std::forward<Args>(args)...));
	}

protected:
	template <typename Lookup>
	Iterator FindIterator(const Lookup& lookup)
	{
		Node* node = FindNode(lookup);

		if (node == nullptr)
		{
			return end();
		}

		return Iterator(this, BucketIndex(node->Hash), node);
	}

	template <typename Lookup>
	ConstIterator FindIterator(const Lookup& lookup) const
	{
		Node* node = FindNode(lookup);

		if (node == nullptr)
		{
			return end();
		}

		return ConstIterator(this, BucketIndex(node->Hash), node);
	}

	template <typename Lookup>
	Value* FindItem(const Lookup& lookup) const
	{
		Node* node = FindNode(lookup);

		if (node == nullptr)
		{
			return nullptr;
		}

		return &node->Item;
	}

	template <typename Key, typename Make>
	InsertResult<Value> TryEmplaceWith(const Key& key, Make&& make)
	{
		const uint64 hash = ComputeHash(key);

		if (Node* node = FindNode(key, hash))
		{
			return {&node->Item, false};
		}

		Node* node = InsertNode(hash, std::forward<Make>(make));
		CR_ASSERT(
			ComputeHash(kKeyByFn(node->Item)) == hash,
			"The new element hashes differently from the key it was inserted under");

		return {&node->Item, true};
	}

private:
	static constexpr size_t kMinBuckets = 16;
	static constexpr size_t kFirstChunkNodes = 16;
	static constexpr size_t kMaxChunkNodes = 1024;

	struct Node
	{
		Node* pNext = nullptr;
		uint64 Hash = 0;
		Value Item;

		template <typename Make>
		Node(uint64 hash, Make&& make) : Hash(hash), Item(make())
		{
		}
	};

	struct FreeSlot
	{
		FreeSlot* pNext;
	};

	struct Chunk
	{
		Chunk* pNext = nullptr;
		size_t Capacity = 0;
		size_t Used = 0;
	};

	static constexpr size_t kChunkAlignment = std::max(alignof(Chunk), alignof(Node));
	static constexpr size_t kChunkHeaderBytes = AlignUp(sizeof(Chunk), kChunkAlignment);

	static constexpr size_t MaxSizeFor(size_t bucket_count)
	{
		return bucket_count / 4 * 3;
	}

	CR_FORCEINLINE size_t BucketIndex(uint64 hash) const
	{
		return static_cast<size_t>(MixHash(hash)) & (mBuckets.Size() - 1);
	}

	template <typename Lookup>
	Node* FindNode(const Lookup& lookup) const
	{
		return FindNode(lookup, ComputeHash(lookup));
	}

	template <typename Lookup>
	Node* FindNode(const Lookup& lookup, uint64 hash) const
	{
		if (mBuckets.IsEmpty())
		{
			return nullptr;
		}

		for (Node* node = mBuckets[BucketIndex(hash)]; node != nullptr; node = node->pNext)
		{
			if (node->Hash == hash && ContainerKeyEqual{}(kKeyByFn(node->Item), lookup))
			{
				return node;
			}
		}

		return nullptr;
	}

	template <typename Lookup>
	bool EraseLookup(const Lookup& lookup)
	{
		if (mBuckets.IsEmpty())
		{
			return false;
		}

		const uint64 hash = ComputeHash(lookup);
		Node** link = &mBuckets[BucketIndex(hash)];

		while (*link != nullptr)
		{
			Node* node = *link;

			if (node->Hash == hash && ContainerKeyEqual{}(kKeyByFn(node->Item), lookup))
			{
				UnlinkNode(link);

				return true;
			}

			link = &node->pNext;
		}

		return false;
	}

	void UnlinkNode(Node** link)
	{
		Node* node = *link;
		*link = node->pNext;
		ReleaseNode(node);
		--mSize;
		mIteratorSentinel.Invalidate();
	}

	template <typename Make>
	Node* InsertNode(uint64 hash, Make&& make)
	{
		Reserve(mSize + 1);

		Node* node = ::new (AllocateNodeMemory()) Node(hash, std::forward<Make>(make));
		Node*& head = mBuckets[BucketIndex(hash)];
		node->pNext = head;
		head = node;

		++mSize;
		mIteratorSentinel.Invalidate();

		return node;
	}

	void Rehash(size_t bucket_count)
	{
		CR_ASSERT(IsPowerOfTwo(bucket_count));

		Array<Node*, A> buckets(bucket_count);
		const size_t mask = bucket_count - 1;

		for (Node* head : mBuckets)
		{
			Node* node = head;

			while (node != nullptr)
			{
				Node* next = node->pNext;
				Node*& target = buckets[static_cast<size_t>(MixHash(node->Hash)) & mask];
				node->pNext = target;
				target = node;
				node = next;
			}
		}

		mBuckets = std::move(buckets);
		mIteratorSentinel.Invalidate();
	}

	void* AllocateNodeMemory()
	{
		if constexpr (Policy == EHashTablePolicy::NotPooled)
		{
			return mAllocator.Allocate(sizeof(Node), alignof(Node));
		}
		else
		{
			if (mpFreeSlots != nullptr)
			{
				FreeSlot* slot = mpFreeSlots;
				mpFreeSlots = slot->pNext;

				return slot;
			}

			if (mpChunks == nullptr || mpChunks->Used == mpChunks->Capacity)
			{
				AddChunk();
			}

			std::byte* nodes = reinterpret_cast<std::byte*>(mpChunks) + kChunkHeaderBytes;

			return nodes + mpChunks->Used++ * sizeof(Node);
		}
	}

	void AddChunk()
	{
		size_t capacity = kFirstChunkNodes;

		if (mpChunks != nullptr)
		{
			capacity = std::min(mpChunks->Capacity * 2, kMaxChunkNodes);
		}

		void* memory = mAllocator.Allocate(kChunkHeaderBytes + capacity * sizeof(Node), kChunkAlignment);
		CR_ASSERT(memory != nullptr, "Allocator returned no memory");

		mpChunks = ::new (memory) Chunk{mpChunks, capacity, 0};
	}

	void ReleaseNode(Node* node)
	{
		node->~Node();

		if constexpr (Policy == EHashTablePolicy::NotPooled)
		{
			mAllocator.Free(node);
		}
		else
		{
			FreeSlot* slot = ::new (static_cast<void*>(node)) FreeSlot{mpFreeSlots};
			mpFreeSlots = slot;
		}
	}

	void ReleaseEverything()
	{
		Clear();

		while (mpChunks != nullptr)
		{
			Chunk* next = mpChunks->pNext;
			mAllocator.Free(mpChunks);
			mpChunks = next;
		}

		mpFreeSlots = nullptr;
		mBuckets = Array<Node*, A>();
	}

	void CopyFrom(const HashTable& other)
	{
		Reserve(other.mSize);

		for (const Node* head : other.mBuckets)
		{
			for (const Node* node = head; node != nullptr; node = node->pNext)
			{
				InsertNode(node->Hash, [node]() -> Value { return node->Item; });
			}
		}
	}

	void TakeFrom(HashTable& other)
	{
		mBuckets = std::move(other.mBuckets);
		mpChunks = std::exchange(other.mpChunks, nullptr);
		mpFreeSlots = std::exchange(other.mpFreeSlots, nullptr);
		mSize = std::exchange(other.mSize, 0);

		mIteratorSentinel.Invalidate();
		other.mIteratorSentinel.Invalidate();
	}

	CR_NO_UNIQUE_ADDRESS A mAllocator;
	Array<Node*, A> mBuckets;
	Chunk* mpChunks = nullptr;
	FreeSlot* mpFreeSlots = nullptr;
	size_t mSize = 0;
	CR_NO_UNIQUE_ADDRESS IteratorSentinel mIteratorSentinel;
};

} // namespace CR
