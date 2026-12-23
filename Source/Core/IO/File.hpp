// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Error.hpp>
#include <Core/Format.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <charconv>
#include <cstdio>
#include <type_traits>

namespace CR {

class File
{
public:
	enum class EDataType
	{
		Text = 0,
		Binary,
	};

	enum class EModType
	{
		Read = 0,
		Write,
	};

	class Lock
	{
	public:
		explicit Lock(File& file);
		~Lock();

		Lock(const Lock&) = delete;
		Lock& operator=(const Lock&) = delete;

	private:
		std::FILE* mpStream;
	};

	File() = default;

	File(File&& other) noexcept;
	File& operator=(File&& other) noexcept;

	File(const File&) = delete;
	File& operator=(const File&) = delete;

	~File();

	static File& StandardOutput();

	static File& StandardError();

	Result<> Open(StringView path, EModType mod_type, EDataType data_type);

	Result<> Close();

	bool IsFileOpen() const
	{
		return mpHandle != nullptr;
	}

	bool IsInteractive() const;

	Result<uint64> GetFileSize();

	Result<uint64> GetPosition() const;

	Result<> SeekTo(uint64 index);

	Result<> SeekBy(uint32 by);

	Result<> SeekToEnd();

	template <typename T>
		requires std::is_trivially_copyable_v<T>
	Result<Span<T>> Read(Span<T> out_buffer)
	{
		CR_TRY_ASSIGN(const uint64 bytes_read, ReadRaw(out_buffer.Data(), out_buffer.Size() * sizeof(T)));

		return Span<T>(out_buffer.Data(), static_cast<size_t>(bytes_read / sizeof(T)));
	}

	template <typename T>
		requires std::is_trivially_copyable_v<T>
	Result<Array<T>> Read()
	{
		if (!CanRead())
		{
			return CR_MAKE_ERROR("The file can't be read");
		}

		CR_TRY_ASSIGN(const ByteBuffer bytes, ReadRemainingBytes());

		const size_t count = bytes.Size() / sizeof(T);
		const size_t leftover = bytes.Size() - count * sizeof(T);

		if (leftover != 0)
		{
			CR_TRY(SeekTo(mPosition > leftover ? mPosition - leftover : 0));
		}

		Array<T> items;
		items.ResizeUninitialized(count);
		Memory::Copy(static_cast<void*>(items.Data()), static_cast<const void*>(bytes.Data()), count * sizeof(T));

		return items;
	}

	Result<String> ReadString();

	Result<bool> ReadLine(Span<char> out_buffer, StringView& out_line, bool* out_line_ended = nullptr);

	Result<uint64> ReadRaw(void* data, uint64 size);

	Result<> WriteRaw(const void* data, uint64 size);

	Result<> Write(StringView text);

	Result<> Write(char character);

	template <typename T>
		requires std::is_integral_v<T>
	Result<> Write(T value)
	{
		if (mDataType == EDataType::Binary)
		{
			return WriteRaw(&value, sizeof(value));
		}

		char digits[24];
		const std::to_chars_result converted = std::to_chars(digits, digits + sizeof(digits), value);

		return WriteRaw(digits, static_cast<uint64>(converted.ptr - digits));
	}

	template <typename... Values>
	Result<> WriteMulti(const Values&... values)
	{
		Result<> result;
		((result = result.has_value() ? Write(values) : std::move(result)), ...);

		return result;
	}

	Result<> Flush();

private:
	File(std::FILE* handle, EModType mod_type, EDataType data_type);

	bool CanRead() const
	{
		return mpHandle != nullptr && mModType == EModType::Read;
	}

	bool CanWrite() const
	{
		return mpHandle != nullptr && mModType == EModType::Write;
	}

	uint64 CurrentSize() const;

	Result<ByteBuffer> ReadRemainingBytes();

	Result<> SyncPosition();

	void AdvancePosition(uint64 count);

	Result<> NotOpen() const;

	std::FILE* mpHandle = nullptr;
	uint64 mPosition = 0;
	uint64 mFilePosition = 0;
	uint64 mSize = 0;
	EModType mModType = EModType::Read;
	EDataType mDataType = EDataType::Text;
	bool mbOwned = true;
};

} // namespace CR
