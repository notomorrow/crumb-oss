// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Pancake/PancakeRecipe.hpp>

#include <Core/IO/FileSystem.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/Pancake/PancakeDocument.hpp>
#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <utility>

namespace CR {

using namespace PancakeDetail;

namespace {

Result<PancakeNeed> ReadNeed(const CDFMember& member)
{
	PancakeNeed need;
	need.Folder = member.Name;

	if (Result<> valid = ValidatePathSegment(need.Folder.View()); !valid)
	{
		return MakeLocatedError(member.Location, "{}", valid.error().Message());
	}

	CR_TRY_ASSIGN(const String text, ReadText(member));
	StringView stream = text.View();

	if (const size_t at = stream.FindLast('@'); at != kInvalidIndex)
	{
		Result<ChangeId> change = ParseChangeNumber(stream.Substring(at));

		if (!change)
		{
			return MakeLocatedError(member.Location, "{}", change.error().Message());
		}

		need.Change = *change;
		stream = stream.Substring(0, at);
	}

	if (Result<> valid = ValidateStreamRoot(stream); !valid)
	{
		return MakeLocatedError(member.Location, "{}", valid.error().Message());
	}

	need.Stream = stream;

	return need;
}

Result<> ReadNeeds(const CDFMember& member, Array<PancakeNeed>& out_needs)
{
	const CDFNode& value = member.pValue->Resolve();

	if (value.Type != ECDFNodeType::Object || value.IsTypedObject())
	{
		return MakeLocatedError(member.Location, "Needs must be an object such as {{ glue = \"//glue/Main\" }}");
	}

	for (const CDFMember& entry : value.Members)
	{
		CR_TRY_ASSIGN(PancakeNeed need, ReadNeed(entry));
		out_needs.PushBack(std::move(need));
	}

	return {};
}

Result<PancakeBuildRecipe> ReadBuild(const CDFMember& member)
{
	const CDFNode& value = member.pValue->Resolve();

	if (value.Type != ECDFNodeType::Object || value.IsTypedObject())
	{
		return MakeLocatedError(member.Location, "{} must be an object with Steps and Output", member.Name);
	}

	PancakeBuildRecipe build;

	for (const CDFMember& setting : value.Members)
	{
		if (setting.Name == "Steps")
		{
			CR_TRY_ASSIGN(build.Steps, ReadTextList(setting));
		}
		else if (setting.Name == "Output")
		{
			CR_TRY_ASSIGN(build.Output, ReadRelativePath(setting));
		}
		else if (setting.Name == "Run")
		{
			CR_TRY_ASSIGN(build.Run, ReadRelativePath(setting));
		}
		else
		{
			return MakeLocatedError(setting.Location, "{}.{} is not a pancake setting", member.Name, setting.Name);
		}
	}

	if (build.Steps.IsEmpty() || build.Output.IsEmpty())
	{
		return MakeLocatedError(member.Location, "{} must have Steps and Output", member.Name);
	}

	return build;
}

} // namespace

Result<PancakeRecipe> PancakeRecipe::Parse(StringView text, StringView file_name)
{
	CR_TRY_ASSIGN(const CDFDocument document, ReadObjectDocument(text, file_name, "Pancake"));
	PancakeRecipe recipe;

	const struct
	{
		StringView Name;
		Optional<PancakeBuildRecipe>* pBuild;
	} builds[] = {{"Build", &recipe.Build}, {"Windows", &recipe.Windows}, {"Linux", &recipe.Linux}, {"MacOS", &recipe.MacOS}};

	for (const CDFMember& member : GetDocumentObject(document).Members)
	{
		if (member.Name == "Needs")
		{
			CR_TRY(ReadNeeds(member, recipe.Needs));

			continue;
		}

		bool known = false;

		for (const auto& build : builds)
		{
			if (member.Name == build.Name)
			{
				CR_TRY_ASSIGN(*build.pBuild, ReadBuild(member));
				known = true;
				break;
			}
		}

		if (!known)
		{
			return MakeLocatedError(member.Location, "{} is not a pancake setting", member.Name);
		}
	}

	return recipe;
}

Result<PancakeRecipe> PancakeRecipe::Load(StringView path)
{
	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(path));

	return Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), path);
}

Result<PancakeBuildRecipe> PancakeRecipe::GetForThisPlatform() const
{
#if CR_PLATFORM_WINDOWS
	const Optional<PancakeBuildRecipe>& own = Windows;
	constexpr StringView platform = "Windows";
#elif CR_PLATFORM_MACOS
	const Optional<PancakeBuildRecipe>& own = MacOS;
	constexpr StringView platform = "MacOS";
#else
	const Optional<PancakeBuildRecipe>& own = Linux;
	constexpr StringView platform = "Linux";
#endif

	if (own.HasValue())
	{
		return *own;
	}

	if (Build.HasValue())
	{
		return *Build;
	}

	return CR_MAKE_ERROR("{} has no {} recipe", kFileName, platform);
}

} // namespace CR
