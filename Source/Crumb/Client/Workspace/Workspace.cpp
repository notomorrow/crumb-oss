// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/Workspace.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Client/Workspace/UnicodeNormalization.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>

#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

namespace CR {

namespace {

std::filesystem::path ToFileSystemPath(StringView text)
{
	return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.Data()), text.Size()));
}

String FromFileSystemPath(const std::filesystem::path& path)
{
	const std::u8string text = path.generic_u8string();

	return StringView(reinterpret_cast<const char*>(text.data()), text.size());
}

String WithoutTrailingSlash(String path)
{
	while (path.Size() > 1 && path.View().EndsWith("/") && !path.View().EndsWith(":/"))
	{
		path.Truncate(path.Size() - 1);
	}

	return path;
}

Result<String> MakeAbsolute(StringView path)
{
	if (!IsUsablePath(path) || path.IsEmpty())
	{
		return CR_MAKE_ERROR("'{}' is not a usable path", path);
	}

	const String slashed = NormalizeSlashes(path);

	if (IsAbsolutePath(slashed.View()))
	{
		return WithoutTrailingSlash(CollapseDotSegments(slashed.View()));
	}

	std::error_code error;
	const std::filesystem::path absolute = std::filesystem::absolute(ToFileSystemPath(slashed.View()), error);

	if (error)
	{
		return CR_MAKE_ERROR("Can't make '{}' absolute", path);
	}

	return WithoutTrailingSlash(CollapseDotSegments(FromFileSystemPath(absolute).View()));
}

String MakeCanonical(StringView path)
{
	std::error_code error;
	const std::filesystem::path canonical = std::filesystem::weakly_canonical(ToFileSystemPath(path), error);

	if (error)
	{
		return path;
	}

	return WithoutTrailingSlash(FromFileSystemPath(canonical));
}

bool IsSameRootText(StringView left, StringView right)
{
	if (left == right)
	{
		return true;
	}

	const String left_nfc = NormalizeToNfc(left);
	const String right_nfc = NormalizeToNfc(right);

#if CR_PLATFORM_WINDOWS || CR_PLATFORM_MACOS
	return FoldPathCase(left_nfc.View()) == FoldPathCase(right_nfc.View());
#else
	return left_nfc == right_nfc;
#endif
}

Optional<String> StripRoot(StringView path, StringView root)
{
	const auto strip_exact = [](StringView text, StringView prefix) -> Optional<String> {
		if (text.Size() < prefix.Size() || !IsSameRootText(text.Substring(0, prefix.Size()), prefix))
		{
			return {};
		}

		if (text.Size() == prefix.Size())
		{
			return String();
		}

		if (prefix.EndsWith("/"))
		{
			return String(text.Substring(prefix.Size()));
		}

		if (text[prefix.Size()] != '/')
		{
			return {};
		}

		return String(text.Substring(prefix.Size() + 1));
	};

	if (Optional<String> direct = strip_exact(path, root))
	{
		return direct;
	}

	const String path_nfc = NormalizeToNfc(path);
	const String root_nfc = NormalizeToNfc(root);

	if (path_nfc.View() == path && root_nfc.View() == root)
	{
		return {};
	}

	return strip_exact(path_nfc.View(), root_nfc.View());
}

bool IsStateFolderPath(StringView relative)
{
	const String folded = FoldPathCase(relative);
	const StringView view = folded.View();

	return view == Workspace::kStateFolderName ||
	       (view.StartsWith(Workspace::kStateFolderName) && view.Size() > Workspace::kStateFolderName.Size() && view[Workspace::kStateFolderName.Size()] == '/');
}

} // namespace

Result<String> Workspace::FindRoot(StringView start_folder)
{
	CR_TRY_ASSIGN(const String start, MakeAbsolute(start_folder));
	String folder = start;

	for (;;)
	{
		if (FolderExists(JoinPath(folder.View(), kStateFolderName).View()))
		{
			return folder;
		}

		const StringView parent = FolderOf(folder.View());

		if (parent.IsEmpty() || parent.Size() >= folder.Size())
		{
			break;
		}

		const String next = WithoutTrailingSlash(parent);

		if (next.Size() >= folder.Size())
		{
			break;
		}

		folder = next;
	}

	return CR_MAKE_ERROR("{} is not in a workspace: no folder above it holds {}", start, kStateFolderName);
}

Result<Workspace> Workspace::Find(StringView start_folder)
{
	CR_TRY_ASSIGN(const String root, FindRoot(start_folder));

	return Open(root.View());
}

Result<Workspace> Workspace::Open(StringView root)
{
	Workspace workspace;
	CR_TRY_ASSIGN(workspace.mRoot, MakeAbsolute(root));
	workspace.mCanonicalRoot = MakeCanonical(workspace.mRoot.View());

	if (!FolderExists(workspace.GetStateFolder().View()))
	{
		return CR_MAKE_ERROR("{} is not a workspace: it has no {} folder", workspace.mRoot, kStateFolderName);
	}

	CR_TRY_ASSIGN(workspace.mConfig, WorkspaceConfig::Load(workspace.GetConfigPath().View()));
	const String state_path = JoinPath(workspace.GetStateFolder().View(), kStateFileName);

	if (!FileExists(state_path.View()))
	{
		return CR_MAKE_ERROR("The workspace {} has lost its state, {}", workspace.mRoot, state_path);
	}

	CR_TRY_ASSIGN(workspace.mHaveList, HaveList::Open(state_path.View(), false));
	CR_TRY(CreateFolders(workspace.GetCacheFolder().View()));
	CR_TRY(CreateFolders(workspace.GetTempFolder().View()));

	return workspace;
}

Result<Workspace> Workspace::Create(StringView root, const WorkspaceConfig& config)
{
	CR_TRY(config.Validate());
	CR_TRY_ASSIGN(const String absolute_root, MakeAbsolute(root));

	if (Result<String> existing = FindRoot(absolute_root.View()); existing)
	{
		return CR_MAKE_ERROR("{} is already inside the workspace at {}", absolute_root, *existing);
	}

	CR_TRY(CreateFolders(absolute_root.View()));
	const String state_folder = JoinPath(absolute_root.View(), kStateFolderName);

	Result<Workspace> created = [&]() -> Result<Workspace> {
		CR_TRY(CreateFolders(state_folder.View()));
		CR_TRY(CreateFolders(JoinPath(state_folder.View(), kCacheFolderName).View()));
		CR_TRY(CreateFolders(JoinPath(state_folder.View(), kTempFolderName).View()));
		CR_TRY(config.Save(JoinPath(state_folder.View(), kConfigFileName).View()));
		CR_TRY(HaveList::Open(JoinPath(state_folder.View(), kStateFileName).View(), true));

		return Open(absolute_root.View());
	}();

	if (!created)
	{
		(void)RemoveFolder(state_folder.View());
	}

	return created;
}

Result<> Workspace::SetConfig(WorkspaceConfig config)
{
	CR_TRY(config.Save(GetConfigPath().View()));
	mConfig = std::move(config);

	return {};
}

String Workspace::GetStateFolder() const
{
	return JoinPath(mRoot.View(), kStateFolderName);
}

String Workspace::GetConfigPath() const
{
	return Format("{}/{}/{}", mRoot, kStateFolderName, kConfigFileName);
}

String Workspace::GetCacheFolder() const
{
	return Format("{}/{}/{}", mRoot, kStateFolderName, kCacheFolderName);
}

String Workspace::GetTempFolder() const
{
	return Format("{}/{}/{}", mRoot, kStateFolderName, kTempFolderName);
}

String Workspace::GetIgnorePath() const
{
	return JoinPath(mRoot.View(), kIgnoreFileName);
}

String Workspace::MakeTempPath() const
{
	return Format("{}/{}/{}/{}.tmp", mRoot, kStateFolderName, kTempFolderName, UUID().ToString());
}

Result<> Workspace::ClearTempFolder() const
{
	const String folder = GetTempFolder();
	CR_TRY(RemoveFolder(folder.View()));

	return CreateFolders(folder.View());
}

Result<String> Workspace::ToRelative(StringView text, StringView current_folder) const
{
	String local;

	if (IsAbsolutePath(NormalizeSlashes(text).View()) || current_folder.IsEmpty())
	{
		local = IsAbsolutePath(NormalizeSlashes(text).View()) ? String(text) : JoinPath(mRoot.View(), text);
	}
	else
	{
		local = JoinPath(current_folder, text);
	}

	CR_TRY_ASSIGN(const String absolute, MakeAbsolute(local.View()));
	Optional<String> relative = StripRoot(absolute.View(), mRoot.View());
	String canonical;

	if (!relative.HasValue())
	{
		canonical = MakeCanonical(absolute.View());
		relative = StripRoot(canonical.View(), mCanonicalRoot.View());
	}

	if (!relative.HasValue())
	{
		return CR_MAKE_ERROR("{} is outside the workspace at {}", absolute, mRoot);
	}

	if (relative->IsEmpty())
	{
		return String();
	}

	const String normalized = NormalizeToNfc(relative->View());

	if (IsStateFolderPath(normalized.View()))
	{
		return CR_MAKE_ERROR("{} is inside the workspace's own {} folder", absolute, kStateFolderName);
	}

	return normalized;
}

Result<String> Workspace::ToStreamPath(StringView local_path) const
{
	if (!IsAbsolutePath(NormalizeSlashes(local_path).View()))
	{
		return CR_MAKE_ERROR("'{}' is not an absolute path", local_path);
	}

	CR_TRY_ASSIGN(const String relative, ToRelative(local_path, StringView()));

	return LocalNameToStreamPath(relative.View());
}

Result<String> Workspace::LocalNameToStreamPath(StringView relative_path) const
{
	if (relative_path.IsEmpty())
	{
		return CR_MAKE_ERROR("The workspace root itself is not a file");
	}

	String path = NormalizeToNfc(relative_path);

	if (IsStateFolderPath(path.View()))
	{
		return CR_MAKE_ERROR("{} is inside the workspace's own {} folder", path, kStateFolderName);
	}

	Result<> valid = ValidateStreamPath(path.View());

	if (!valid)
	{
		return CR_MAKE_ERROR("'{}' can't be a depot path: {}", path, valid.error().Message());
	}

	return path;
}

Result<String> Workspace::ToLocalPath(StringView stream_path) const
{
	Result<> valid = ValidateStreamPath(stream_path);

	if (!valid)
	{
		return CR_MAKE_ERROR("'{}' is not a stream path: {}", stream_path, valid.error().Message());
	}

	if (IsStateFolderPath(stream_path))
	{
		return CR_MAKE_ERROR("{} is inside the workspace's own {} folder", stream_path, kStateFolderName);
	}

	return JoinPath(mRoot.View(), stream_path);
}

Result<DepotPath> Workspace::ToDepotPath(StringView stream_path) const
{
	return DepotPath::FromParts(mConfig.Stream.View(), stream_path);
}

Result<String> Workspace::ResolveStreamPath(StringView text, StringView current_folder) const
{
	if (text.StartsWith("//"))
	{
		CR_TRY_ASSIGN(const DepotPath path, DepotPath::Parse(NormalizeToNfc(text).View()));

		if (FoldPathCase(path.StreamRoot()) != FoldPathCase(mConfig.Stream.View()))
		{
			return CR_MAKE_ERROR("{} is not in this workspace's stream {}", path, mConfig.Stream);
		}

		return LocalNameToStreamPath(path.StreamPath());
	}

	CR_TRY_ASSIGN(const String relative, ToRelative(text, current_folder));

	return LocalNameToStreamPath(relative.View());
}

Result<String> Workspace::ResolveStreamPattern(StringView text, StringView current_folder) const
{
	String relative;

	if (text.StartsWith("//"))
	{
		const String normalized = NormalizeToNfc(text);
		const String stream_prefix = Format("{}/", mConfig.Stream);

		if (normalized.Size() <= stream_prefix.Size() ||
		    FoldPathCase(normalized.View().Substring(0, stream_prefix.Size())) != FoldPathCase(stream_prefix.View()))
		{
			return CR_MAKE_ERROR("{} is not in this workspace's stream {}", text, mConfig.Stream);
		}

		relative = normalized.View().Substring(stream_prefix.Size());
	}
	else
	{
		CR_TRY_ASSIGN(relative, ToRelative(text, current_folder));
	}

	if (relative.IsEmpty())
	{
		relative = "...";
	}

	CR_TRY(PathPattern::Parse(relative.View()));

	return relative;
}

} // namespace CR
