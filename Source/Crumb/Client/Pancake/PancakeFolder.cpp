// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Pancake/PancakeFolder.hpp>

#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Pancake/InstalledPancake.hpp>

#include <algorithm>
#include <utility>

namespace CR::PancakeDetail {

Result<PancakeFolderContent> ListPancakeFolder(StringView folder)
{
	PancakeFolderContent content;
	Array<String> pending;
	pending.PushBack(String());

	while (!pending.IsEmpty())
	{
		const String inside = std::move(pending.Back());
		pending.PopBack();
		Array<FolderEntry> entries;
		CR_TRY(ListFolder(inside.IsEmpty() ? folder : JoinPath(folder, inside.View()).View(), entries));

		if (entries.IsEmpty() && !inside.IsEmpty())
		{
			content.EmptyFolders.PushBack(inside);
		}

		for (FolderEntry& entry : entries)
		{
			String path = inside.IsEmpty() ? std::move(entry.Name) : JoinPath(inside.View(), entry.Name.View());

			if (entry.Kind == EFolderEntry::Folder)
			{
				pending.PushBack(std::move(path));
			}
			else if (path != InstalledPancake::kFileName)
			{
				content.Files.PushBack(std::move(path));
			}
		}
	}

	std::sort(content.Files.begin(), content.Files.end(), [](const String& left, const String& right) {
		return left.View() < right.View();
	});

	return content;
}

} // namespace CR::PancakeDetail
