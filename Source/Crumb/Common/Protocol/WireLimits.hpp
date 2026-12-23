// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

inline constexpr size_t kFrameHeadroom = 128 * kKiB;

inline constexpr size_t kMaxFileRecordsPerFrame = 1024;
inline constexpr size_t kMaxChangeRecordsPerFrame = 64;
inline constexpr size_t kMaxRevisionRecordsPerFrame = 64;
inline constexpr size_t kMaxWorkspaceRecordsPerFrame = 8;
inline constexpr size_t kMaxOpenedRecordsPerFrame = 512;
inline constexpr size_t kMaxMoveFilesPerRequest = kMaxOpenedRecordsPerFrame / 2;
inline constexpr size_t kMaxPendingChangeRecordsPerFrame = 64;
inline constexpr size_t kMaxShelfRecordsPerFrame = 64;
inline constexpr size_t kMaxShelvedFileRecordsPerFrame = 512;
inline constexpr size_t kMaxUnshelveFilesPerRequest = 256;
inline constexpr size_t kMaxUnshelveChangesBetween = 64;
inline constexpr size_t kMaxUnshelveRefusalDetailSize = 1024;
inline constexpr size_t kMaxRevisionQueriesPerRequest = kMaxFileRecordsPerFrame;
inline constexpr size_t kMaxPatternsPerRequest = 1024;
inline constexpr size_t kMaxStackRecordsPerFrame = 1024;
inline constexpr size_t kMaxPancakeRecordsPerFrame = 64;
inline constexpr size_t kMaxHashesPerFrame = 65'536;
inline constexpr size_t kMaxChunkEntriesPerFrame = 16'384;
inline constexpr size_t kMaxServerInfoStreams = 4096;
inline constexpr size_t kMaxSubmitFiles = 1u << 20;
inline constexpr size_t kMaxSubmitChunks = 1u << 24;
inline constexpr size_t kMaxContentChunks = kMaxSubmitChunks;

inline constexpr size_t kChunkEntryWireSize = ContentHash::kSize + 4;

static_assert(
	kMaxFileRecordsPerFrame * FileRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of FileRecords at their largest must fit");
static_assert(
	kMaxChangeRecordsPerFrame * ChangeRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of ChangeRecords at their largest must fit");
static_assert(
	kMaxRevisionRecordsPerFrame * RevisionRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of RevisionRecords at their largest must fit");
static_assert(
	kMaxWorkspaceRecordsPerFrame * WorkspaceRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of WorkspaceRecords at their largest must fit");
static_assert(
	kMaxOpenedRecordsPerFrame * OpenedRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of OpenedRecords at their largest must fit");
static_assert(
	kMaxPendingChangeRecordsPerFrame * PendingChangeRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of PendingChangeRecords at their largest must fit");
static_assert(
	kMaxShelfRecordsPerFrame * ShelfRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of ShelfRecords at their largest must fit");
static_assert(
	kMaxShelvedFileRecordsPerFrame * ShelvedFileRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of ShelvedFileRecords at their largest must fit");
static_assert(
	kMaxPatternsPerRequest * (4 + kMaxDepotPathSize) + kMaxViewLines * (4 + kMaxViewLineSize) + kFrameHeadroom <=
		kMaxFramePayload,
	"A request with the most patterns and view lines at their largest must fit");
static_assert(kMaxHashesPerFrame * ContentHash::kSize + kFrameHeadroom <= kMaxFramePayload, "A frame of hashes must fit");
static_assert(
	kMaxServerInfoStreams * (4 + kMaxStreamRootSize) + kFrameHeadroom <= kMaxFramePayload,
	"GetServerInfo's stream list must fit");

} // namespace CR
