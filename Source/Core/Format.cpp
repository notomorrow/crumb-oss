// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Format.hpp>

#include <iterator>

namespace {

class CountingIterator
{
public:
	using iterator_category = std::output_iterator_tag;
	using value_type = void;
	using difference_type = std::ptrdiff_t;
	using pointer = void;
	using reference = void;

	CountingIterator& operator*()
	{
		return *this;
	}

	CountingIterator& operator=(char)
	{
		++mCount;
		return *this;
	}

	CountingIterator& operator++()
	{
		return *this;
	}

	CountingIterator operator++(int)
	{
		return *this;
	}

	size_t Count() const
	{
		return mCount;
	}

private:
	size_t mCount = 0;
};

class LimitedIterator
{
public:
	using iterator_category = std::output_iterator_tag;
	using value_type = void;
	using difference_type = std::ptrdiff_t;
	using pointer = void;
	using reference = void;

	LimitedIterator(char* destination, size_t size) : mpNext(destination), mpEnd(destination + size) {}

	LimitedIterator& operator*()
	{
		return *this;
	}

	LimitedIterator& operator=(char character)
	{
		if (mpNext != mpEnd)
		{
			*mpNext++ = character;
		}

		++mCount;

		return *this;
	}

	LimitedIterator& operator++()
	{
		return *this;
	}

	LimitedIterator operator++(int)
	{
		return *this;
	}

	size_t Count() const
	{
		return mCount;
	}

private:
	char* mpNext;
	char* mpEnd;
	size_t mCount = 0;
};

} // namespace

namespace CR {

size_t FormattedSize(StringView format, std::format_args args)
{
	return std::vformat_to(CountingIterator(), format, args).Count();
}

size_t FormatInto(char* destination, size_t size, StringView format, std::format_args args)
{
	return std::vformat_to(LimitedIterator(destination, size), format, args).Count();
}

} // namespace CR
