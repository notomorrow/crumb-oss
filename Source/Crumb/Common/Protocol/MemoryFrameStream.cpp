// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>

#include <Core/Format.hpp>
#include <Core/Memory/Memory.hpp>

namespace CR {

MemoryFramePipe::MemoryFramePipe() : mClient(mToClient, mToServer), mServer(mToServer, mToClient) {}

size_t MemoryFramePipe::PendingToServer() const
{
	return mToServer.Bytes.Size() - mToServer.ReadOffset;
}

size_t MemoryFramePipe::PendingToClient() const
{
	return mToClient.Bytes.Size() - mToClient.ReadOffset;
}

Result<> MemoryFramePipe::End::ReadExact(ByteView out_bytes)
{
	const size_t available = mIn.Bytes.Size() - mIn.ReadOffset;

	if (out_bytes.Size() > available)
	{
		return CR_MAKE_ERROR("The connection closed after {} of the {} bytes expected", available, out_bytes.Size());
	}

	if (!out_bytes.IsEmpty())
	{
		Memory::Copy(out_bytes.Data(), mIn.Bytes.Data() + mIn.ReadOffset, out_bytes.Size());
	}

	mIn.ReadOffset += out_bytes.Size();

	return {};
}

Result<> MemoryFramePipe::End::WriteAll(ConstByteView bytes)
{
	if (!bytes.IsEmpty())
	{
		mOut.Bytes.InsertRaw(bytes.Data(), bytes.Size());
	}

	return {};
}

} // namespace CR
