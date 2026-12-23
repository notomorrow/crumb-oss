// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

namespace CR {

class Workspace
{
public:
	static constexpr StringView kStateFolderName = ".crumb";
	static constexpr StringView kConfigFileName = "Workspace.cdf";
	static constexpr StringView kStateFileName = "State.db";
	static constexpr StringView kCacheFolderName = "Cache";
	static constexpr StringView kTempFolderName = "Tmp";
	static constexpr StringView kIgnoreFileName = ".crumbignore";

public:
	Workspace() = default;
	Workspace(Workspace&&) noexcept = default;
	Workspace& operator=(Workspace&&) noexcept = default;
	Workspace(const Workspace&) = delete;
	Workspace& operator=(const Workspace&) = delete;

	static Result<String> FindRoot(StringView start_folder);

	static Result<Workspace> Find(StringView start_folder);
	static Result<Workspace> Open(StringView root);
	static Result<Workspace> Create(StringView root, const WorkspaceConfig& config);

	CR_FORCEINLINE StringView GetRoot() const
	{
		return mRoot.View();
	}

	CR_FORCEINLINE const WorkspaceConfig& GetConfig() const
	{
		return mConfig;
	}

	Result<> SetConfig(WorkspaceConfig config);

	CR_FORCEINLINE HaveList& GetHaveList()
	{
		return mHaveList;
	}

	String GetStateFolder() const;
	String GetConfigPath() const;
	String GetCacheFolder() const;
	String GetTempFolder() const;
	String GetIgnorePath() const;

	String MakeTempPath() const;
	Result<> ClearTempFolder() const;

	Result<String> ToStreamPath(StringView local_path) const;
	Result<String> LocalNameToStreamPath(StringView relative_path) const;
	Result<String> ToLocalPath(StringView stream_path) const;
	Result<DepotPath> ToDepotPath(StringView stream_path) const;
	Result<String> ResolveStreamPath(StringView text, StringView current_folder) const;
	Result<String> ResolveStreamPattern(StringView text, StringView current_folder) const;

private:
	Result<String> ToRelative(StringView text, StringView current_folder) const;

private:
	String mRoot;

	String mCanonicalRoot;

	WorkspaceConfig mConfig;
	HaveList mHaveList;
};

} // namespace CR
