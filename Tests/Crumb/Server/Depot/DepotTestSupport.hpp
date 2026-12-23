// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Format.hpp>
#include <Core/Time.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Shared/TempPath.hpp>

namespace CR {




struct DepotFixture
{
	TempPath Root{"Depot", true};
	Depot Store;
	UserId Admin = {};
	StreamId Main = {};
	WorkspaceId Workspace = {};

	DepotResult<> SetUp()
	{
		CR_TRY_ASSIGN(const DepotInitInfo info, Store.Init(Root.View(), "admin", "argon2-hash"));
		Admin = info.Admin;
		CR_TRY_ASSIGN(const DepotRecord depot, Store.CreateDepot("Game"));
		Main = depot.MainStream;
		CR_TRY_ASSIGN(const DepotWorkspace workspace, MakeWorkspace("admin-pc", Admin));
		Workspace = workspace.Id;

		return {};
	}

	DepotResult<DepotWorkspace> MakeWorkspace(StringView name, UserId owner)
	{
		DepotWorkspaceSettings settings;
		settings.Name = name;
		settings.Host = "pc";
		settings.Root = Format("/work/{}", name);
		settings.Stream = Main;
		settings.View.PushBack("...");

		return Store.CreateWorkspace(owner, settings);
	}
};


inline ChunkedContent MakeTestContent(StringView path, uint32 version)
{
	const String text = Format("{} version {}", path, version);
	const ConstByteView bytes(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
	ChunkedContent content;
	content.Id = HashContent(bytes);
	content.Size = text.Size();
	content.Chunks.PushBack(ContentChunk{content.Id, 0, static_cast<uint32>(text.Size())});

	return content;
}


inline DepotResult<> StageMissingChunks(Depot& depot, const DepotBeginResult& begun, Span<const DepotSubmitFile> files)
{
	HashMap<ContentHash, uint32> sizes;

	for (const DepotSubmitFile& file : files)
	{
		for (const ContentChunk& chunk : file.Chunks)
		{
			sizes.Insert(chunk.Hash, chunk.Size);
		}
	}

	Array<DepotChunk> records;

	for (const ContentHash& hash : begun.MissingChunks)
	{
		DepotChunk& record = records.EmplaceBack();
		record.Hash = hash;
		auto found = sizes.Find(hash);

		if (found != sizes.end())
		{
			record.Size = found->Value;
			record.StoredSize = found->Value;
		}
	}

	return depot.RecordStagedChunks(records, Depot::NowSeconds());
}


inline DepotSubmitFile MakeSubmitFile(StringView path, EFileAction action, ChangeId base, const ChunkedContent* content)
{
	DepotSubmitFile file;
	file.Path = path;
	file.Action = action;
	file.BaseChange = base;

	if (content != nullptr)
	{
		file.Content = content->Id;
		file.Size = content->Size;
		file.Chunks = content->Chunks;
	}

	return file;
}


inline void MakeAddFiles(Span<const String> paths, uint32 version, ChangeId base, Array<DepotSubmitFile>& out_files)
{
	for (const String& path : paths)
	{
		const ChunkedContent content = MakeTestContent(path.View(), version);
		out_files.PushBack(MakeSubmitFile(path.View(), EFileAction::Add, base, &content));
	}
}


inline DepotSubmitPlan MakePlan(
	WorkspaceId workspace,
	UserId user,
	Span<const DepotSubmitFile> files,
	StringView description,
	const UUID& key = UUID())
{
	DepotSubmitPlan plan;
	plan.Workspace = workspace;
	plan.User = user;
	plan.SubmitKey = key;
	plan.Change = Depot::kDefaultPendingChange;
	plan.Description = description;
	plan.Files = files;

	return plan;
}



inline DepotResult<> UploadForPlan(Depot& depot, const DepotSubmitPlan& plan, const DepotBeginResult& begun)
{
	CR_TRY(StageMissingChunks(depot, begun, plan.Files));
	Array<ContentHash> unverified;
	CR_TRY(depot.ForEachUnverifiedContent(plan.SubmitKey, [&](const ChunkedContent& content) -> Result<> {
		unverified.PushBack(content.Id);

		return {};
	}));

	for (const ContentHash& id : unverified)
	{
		CR_TRY(depot.SetContentVerified(id, true));
	}

	return {};
}


inline DepotResult<ChangeId> RunSubmit(Depot& depot, const DepotSubmitPlan& plan)
{
	CR_TRY_ASSIGN(const DepotBeginResult begun, depot.BeginSubmit(plan));
	CR_TRY(UploadForPlan(depot, plan, begun));
	CR_TRY_ASSIGN(const DepotCommitResult committed, depot.CommitSubmit(plan.Workspace, plan.User, plan.SubmitKey, plan.Change));

	return committed.Change;
}


inline DepotResult<ChangeId> AddAndSubmit(
	Depot& depot,
	WorkspaceId workspace,
	UserId user,
	Span<const String> paths,
	StringView description)
{
	Array<DepotAddFile> adds;

	for (const String& path : paths)
	{
		adds.PushBack(DepotAddFile{path, FileType::Default(EFileTypeBase::Text)});
	}

	CR_TRY(depot.OpenForAdd(workspace, user, adds));

	Array<DepotSubmitFile> files;
	MakeAddFiles(paths, 1, ChangeId{}, files);

	return RunSubmit(depot, MakePlan(workspace, user, files, description));
}


inline String DescribeState(Depot& depot, StreamId stream, Optional<ChangeId> change)
{
	String text;
	DepotResult<ChangeId> listed = depot.ForEachFileAt(stream, change, DepotFileFilter{}, [&](const DepotRevision& revision) -> Result<> {
		if (!text.IsEmpty())
		{
			text.Append(' ');
		}

		text.Append(Format("{}@{}", revision.Path, revision.Change).View());

		return {};
	});

	if (!listed.has_value())
	{
		return String(listed.error().Message());
	}

	return text;
}


inline int64 CountRows(Depot& depot, StringView table)
{
	DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
	Result<Statement> statement = reader->Prepare(Format("SELECT COUNT(*) FROM {}", table).View());

	if (!statement.has_value() || !statement->Step().value_or(false))
	{
		return -1;
	}

	return statement->GetInt64(0);
}

} // namespace CR
