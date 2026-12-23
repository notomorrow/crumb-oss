// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Memory/InlineAllocator.hpp>
#include <Core/Memory/Memory.hpp>

#include <compare>

namespace CR {

using DefaultStringAllocator = InlineAllocator<24>;

template <IsContainerAllocator A = DefaultStringAllocator>
class BasicString
{
public:
	BasicString() = default;

	BasicString(StringView text)
	{
		Append(text);
	}

	BasicString(const char* text) : BasicString(StringView(text)) {}

	BasicString(const char* chars, size_t size) : BasicString(StringView(chars, size)) {}

	BasicString& operator=(StringView text)
	{
		if (Overlaps(text))
		{
			BasicString copy(text);
			*this = std::move(copy);

			return *this;
		}

		Clear();
		Append(text);

		return *this;
	}

	BasicString& operator=(const char* text)
	{
		return *this = StringView(text);
	}

	CR_FORCEINLINE size_t Size() const
	{
		if (mChars.IsEmpty())
		{
			return 0;
		}

		return mChars.Size() - 1;
	}

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mChars.Size() <= 1;
	}

	CR_FORCEINLINE size_t Capacity() const
	{
		if (mChars.Capacity() == 0)
		{
			return 0;
		}

		return mChars.Capacity() - 1;
	}

	CR_FORCEINLINE char* Data()
	{
		return mChars.Data();
	}

	CR_FORCEINLINE const char* Data() const
	{
		return mChars.Data();
	}

	CR_FORCEINLINE const char* CStr() const
	{
		if (mChars.IsEmpty())
		{
			return "";
		}

		return mChars.Data();
	}

	CR_FORCEINLINE char& operator[](size_t index)
	{
		CR_ASSERT(index < Size(), "String index out of range");
		return mChars[index];
	}

	CR_FORCEINLINE char operator[](size_t index) const
	{
		CR_ASSERT(index < Size(), "String index out of range");
		return mChars[index];
	}

	CR_FORCEINLINE StringView View() const
	{
		return StringView(CStr(), Size());
	}

	CR_FORCEINLINE uint32 CharAt(size_t index) const
	{
		return View().CharAt(index);
	}

	CR_FORCEINLINE operator StringView() const
	{
		return View();
	}

	CR_FORCEINLINE const char* begin() const
	{
		return CStr();
	}

	CR_FORCEINLINE const char* end() const
	{
		return CStr() + Size();
	}

	void Reserve(size_t size)
	{
		mChars.Reserve(size + 1);
	}

	void Clear()
	{
		mChars.Clear();

		if (mChars.Capacity() != 0)
		{
			mChars.PushBack('\0');
		}
	}

	void Append(StringView text)
	{
		if (text.IsEmpty())
		{
			return;
		}

		if (Overlaps(text))
		{
			const BasicString copy(text);
			Append(copy.View());

			return;
		}

		GrowFor(text.Size());

		if (!mChars.IsEmpty())
		{
			mChars.PopBack();
		}

		mChars.Concat(text.Data(), text.Size());
		mChars.PushBack('\0');
	}

	void Append(char ch)
	{
		GrowFor(1);

		// Remove the null-terminator
		if (!mChars.IsEmpty())
		{
			mChars.PopBack();
		}

		mChars.PushBack(ch);
		mChars.PushBack('\0');
	}

	void PushBack(char character)
	{
		Append(StringView(&character, 1));
	}

	void Truncate(size_t length)
	{
		if (length >= Size())
		{
			return;
		}

		// + 1 for the null terminator
		mChars.Resize(length + 1);
		mChars[length] = 0;
	}

	char* AppendUninitialized(size_t count)
	{
		GrowFor(count);

		const size_t size = Size();
		mChars.ResizeUninitialized(size + count + 1);
		mChars[size + count] = '\0';

		return mChars.Data() + size;
	}

	void Resize(size_t size, char fill = '\0')
	{
		const size_t old_size = Size();

		if (size > old_size)
		{
			Memory::Fill(AppendUninitialized(size - old_size), static_cast<uint8>(fill), size - old_size);
			return;
		}

		if (size == 0)
		{
			Clear();
			return;
		}

		mChars.Resize(size + 1);
		mChars[size] = '\0';
	}

	void Insert(size_t position, StringView text)
	{
		CR_ASSERT(position <= Size(), "String insert position out of range");

		if (text.IsEmpty())
		{
			return;
		}

		if (Overlaps(text))
		{
			const BasicString copy(text);
			Insert(position, copy.View());

			return;
		}

		const size_t old_size = Size();
		AppendUninitialized(text.Size());

		char* data = Data();
		Memory::Move(data + position + text.Size(), data + position, old_size - position);
		Memory::Copy(data + position, text.Data(), text.Size());
	}

	void Erase(size_t position, size_t count = kInvalidIndex)
	{
		CR_ASSERT(position <= Size(), "String erase position out of range");

		const size_t erased = std::min(count, Size() - position);

		if (erased == 0)
		{
			return;
		}

		if (erased == Size())
		{
			Clear();
			return;
		}

		mChars.EraseAt(position, erased);
	}

	CR_FORCEINLINE StringView Substring(size_t position, size_t count = kInvalidIndex) const
	{
		return View().Substring(position, count);
	}

	CR_FORCEINLINE size_t Find(StringView text, size_t start = 0) const
	{
		return View().Find(text, start);
	}

	CR_FORCEINLINE size_t Find(char ch, size_t start = 0) const
	{
		return View().Find(ch, start);
	}

	CR_FORCEINLINE size_t FindLast(StringView text) const
	{
		return View().FindLast(text);
	}

	CR_FORCEINLINE size_t FindLast(char ch) const
	{
		return View().FindLast(ch);
	}

	CR_FORCEINLINE bool Contains(StringView text) const
	{
		return View().Contains(text);
	}

	CR_FORCEINLINE bool StartsWith(StringView prefix) const
	{
		return View().StartsWith(prefix);
	}

	CR_FORCEINLINE bool EndsWith(StringView suffix) const
	{
		return View().EndsWith(suffix);
	}

	CR_FORCEINLINE StringView Trimmed() const
	{
		return View().Trimmed();
	}

	BasicString& operator+=(StringView text)
	{
		Append(text);
		return *this;
	}

	BasicString& operator+=(char character)
	{
		PushBack(character);
		return *this;
	}

	friend BasicString operator+(const BasicString& left, StringView right)
	{
		BasicString result;
		result.Reserve(left.Size() + right.Size());
		result.Append(left.View());
		result.Append(right);

		return result;
	}

	bool operator==(const BasicString& other) const
	{
		return View() == other.View();
	}

	bool operator==(StringView other) const
	{
		return View() == other;
	}

	bool operator==(const char* other) const
	{
		return View() == StringView(other);
	}

	std::strong_ordering operator<=>(const BasicString& other) const
	{
		return View() <=> other.View();
	}

	std::strong_ordering operator<=>(StringView other) const
	{
		return View() <=> other;
	}

	std::strong_ordering operator<=>(const char* other) const
	{
		return View() <=> StringView(other);
	}

	uint64 GetHash() const
	{
		return View().GetHash();
	}

private:
	void GrowFor(size_t count)
	{
		const size_t needed = Size() + count + 1;

		if (needed > mChars.Capacity())
		{
			mChars.Reserve(std::max(needed, mChars.Capacity() * 2));
		}
	}

	bool Overlaps(StringView text) const
	{
		const uintptr begin = reinterpret_cast<uintptr>(Data());
		const uintptr text_begin = reinterpret_cast<uintptr>(text.Data());

		return begin != 0 && text_begin >= begin && text_begin <= begin + Size();
	}

	Array<char, A> mChars;
};

using String = BasicString<>;

template <IsContainerAllocator A>
struct HashLookup<BasicString<A>, StringView> : TextLookup
{
};

template <IsContainerAllocator A>
struct HashLookup<BasicString<A>, const char*> : TextLookup
{
};

template <IsContainerAllocator A>
struct HashLookup<BasicString<A>, char*> : TextLookup
{
};

template <IsContainerAllocator A, size_t N>
struct HashLookup<BasicString<A>, char[N]> : TextLookup
{
};

template <IsContainerAllocator A, IsContainerAllocator B>
	requires(!std::is_same_v<A, B>)
struct HashLookup<BasicString<A>, BasicString<B>> : TextLookup
{
};

template <IsContainerAllocator A>
struct HashLookup<StringView, BasicString<A>> : TextLookup
{
};

} // namespace CR
