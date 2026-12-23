// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Time.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>

#include <atomic>
#include <chrono>
#include <thread>

using namespace CR;

namespace {


ByteBuffer MakeNoiseBytes(size_t size)
{
	ByteBuffer bytes(size, false);
	uint64 state = 0x9E3779B97F4A7C15ull;

	for (size_t index = 0; index < size; ++index)
	{
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		bytes.Data()[index] = static_cast<std::byte>(state >> 24);
	}

	return bytes;
}



template <typename TUnblock>
Optional<uint64> TimeStop(Server& server, uint64 limit_ms, TUnblock&& unblock)
{
	std::atomic<bool> stopped = false;
	const uint64 start = NowMilliseconds();
	std::thread stopper([&server, &stopped] {
		server.Stop();
		stopped.store(true);
	});

	while (!stopped.load() && NowMilliseconds() - start < limit_ms)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}

	const bool in_time = stopped.load();
	const uint64 elapsed = NowMilliseconds() - start;

	if (!in_time)
	{
		unblock();
	}

	stopper.join();

	if (!in_time)
	{
		return {};
	}

	return elapsed;
}

} // namespace

TEST_CASE("Stop returns promptly while a client that stopped reading is sent a large chunk download")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());

	constexpr size_t kContentBytes = 64 * 1024 * 1024;
	const SessionTestContent content = MakeSessionContent(MakeNoiseBytes(kContentBytes));

	SessionTestClient owner;
	REQUIRE(owner.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(owner.CreateWorkspace("stop-ws").has_value());
	REQUIRE(owner.UseWorkspace("stop-ws").has_value());
	const String path("Big.bin");
	const SessionTestContent* contents[] = {&content};
	const Span<const SessionTestContent* const> content_list(contents, 1);
	REQUIRE(owner.SubmitFiles(Span<const String>(&path, 1), content_list, "big").has_value());
	owner.Close();

	SessionTestClient stalled;
	REQUIRE(stalled.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	GetChunksRequest get;

	for (const ContentChunk& chunk : content.Content.Chunks)
	{
		get.Hashes.PushBack(chunk.Hash);
	}

	REQUIRE(stalled.Send(get).has_value());

	std::this_thread::sleep_for(std::chrono::milliseconds(500));

	const Optional<uint64> elapsed = TimeStop(server.Instance, 10'000, [&stalled] { stalled.Close(); });
	REQUIRE(elapsed.HasValue());
	MESSAGE("Stop took ", *elapsed, " ms with a stalled 64 MiB chunk download in flight");
	CHECK(*elapsed < 5'000);
	stalled.Close();
}
