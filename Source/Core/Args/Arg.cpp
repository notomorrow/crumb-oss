// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Args/Arg.hpp>

#include <Core/CDF/CDFDocument.hpp>
#include <Core/CDF/CDFNode.hpp>
#include <Core/Characters.hpp>
#include <Core/Error.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>

namespace CR {

namespace {

Array<ArgBase*>& GetArgs()
{
	static Array<ArgBase*> sArgs;
	return sArgs;
}

Array<String>& GetPositional()
{
	static Array<String> sPositional;
	return sPositional;
}

bool StripArgPrefix(StringView name, StringView prefix, StringView& out_rest)
{
	if (prefix.IsEmpty() || name.Size() <= prefix.Size() + 1 || name[prefix.Size()] != '.' || !EqualsIgnoreAsciiCase(name.Substring(0, prefix.Size()), prefix))
	{
		return false;
	}

	out_rest = name.Substring(prefix.Size() + 1);

	return true;
}

ArgBase* FindAppletArgByShortName(StringView short_name, StringView applet_name)
{
	const StringView command = GetAppletCommandName(applet_name);
	const String under_class = Format("{}.{}", applet_name, short_name);

	if (ArgBase* arg = FindArg(under_class.View()))
	{
		return arg;
	}

	if (command.Size() == applet_name.Size())
	{
		return nullptr;
	}

	const String under_command = Format("{}.{}", command, short_name);

	return FindArg(under_command.View());
}

ArgBase* FindLayerArg(StringView name, StringView applet_name)
{
	if (applet_name.IsEmpty())
	{
		return FindArg(name);
	}

	if (ArgBase* arg = FindAppletArgByShortName(name, applet_name))
	{
		return arg;
	}

	StringView rest;

	if (StripArgPrefix(name, applet_name, rest) || StripArgPrefix(name, GetAppletCommandName(applet_name), rest))
	{
		if (ArgBase* arg = FindAppletArgByShortName(rest, applet_name))
		{
			return arg;
		}
	}

	return FindArg(name);
}

bool IsBoolName(const String& name, StringView applet_name)
{
	if (const ArgBase* arg = FindLayerArg(name.View(), applet_name))
	{
		return arg->IsBool();
	}

	return false;
}

bool IsNegativeNumber(StringView word)
{
	return word.Size() >= 2 && word[0] == '-' && (IsDigitCharacter(word[1]) || word[1] == '.');
}

bool GetNodeText(const CDFNode& node, String& out_text)
{
	const CDFNode& value = node.Resolve();

	switch (value.Type)
	{
	case ECDFNodeType::Bool:
	case ECDFNodeType::Integer:
	case ECDFNodeType::Float:
	case ECDFNodeType::String:
	case ECDFNodeType::Ident:
		out_text = value.Text;
		return true;
	default:
		return false;
	}
}

void AppendObjectAssignments(const CDFNode& object, StringView prefix, Array<ArgAssignment>& out_assignments)
{
	for (const CDFMember& member : object.Members)
	{
		String name(member.Name);

		if (!prefix.IsEmpty())
		{
			name = Format("{}.{}", prefix, member.Name);
		}

		if (member.pValue != nullptr && member.pValue->Resolve().Type == ECDFNodeType::Object)
		{
			AppendObjectAssignments(member.pValue->Resolve(), name.View(), out_assignments);
			continue;
		}

		ArgAssignment assignment;
		assignment.Name = std::move(name);
		assignment.bHasValue = member.pValue != nullptr && GetNodeText(*member.pValue, assignment.Value);
		out_assignments.PushBack(std::move(assignment));
	}
}

Error MakeArgError(StringView message, StringView applet_name)
{
	String text(message);

	if (!applet_name.IsEmpty())
	{
		text.Append(Format("\n{} takes these arguments:\n", GetAppletCommandName(applet_name)).View());
		DescribeAppletArgs(applet_name, text);

		return Error(std::move(text));
	}

	text.Append("\nThe arguments are:\n");
	DescribeArgs({}, text);

	return Error(std::move(text));
}

Result<Array<ArgAssignment>> ReadConfigFile(StringView path)
{
	if (!FileExists(path))
	{
		return Array<ArgAssignment>();
	}

	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(path));
	ErrorList errors;
	const StringView source(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
	const CDFDocument document = ReadCDFDocument(source, path, errors);

	if (errors.Size() > 0)
	{
		return CR_MAKE_ERROR("{} can't be read: {}", path, errors.ToString());
	}

	return ReadArgAssignments(document.Root);
}

} // namespace

ArgBase::ArgBase(StringView name, StringView help) : mName(name), mHelp(help)
{
	GetArgs().PushBack(this);
}

ArgBase::~ArgBase()
{
	(void)GetArgs().Remove(this);
}

Array<ArgAssignment> ParseArgAssignments(
	Span<const String> args,
	StringView applet_name,
	Array<String>& out_positional)
{
	Array<ArgAssignment> assignments;

	for (size_t index = 0; index < args.Size(); ++index)
	{
		const StringView arg = args[index].View();
		const bool pending =
			!assignments.IsEmpty() && !assignments.Back().bHasValue && !IsBoolName(assignments.Back().Name, applet_name);

		if (pending && (arg.Size() < 2 || arg[0] != '-' || IsNegativeNumber(arg)))
		{
			assignments.Back().Value = arg;
			assignments.Back().bHasValue = true;
			continue;
		}

		if (arg.Size() < 2 || arg[0] != '-')
		{
			out_positional.PushBack(arg);
			continue;
		}

		StringView name = arg.Substring(1);
		ArgAssignment assignment;
		const size_t equals = name.Find('=');

		if (equals != kInvalidIndex)
		{
			assignment.Value = name.Substring(equals + 1);
			assignment.bHasValue = true;
			name = name.Substring(0, equals);
		}

		assignment.Name = name;
		assignments.PushBack(std::move(assignment));
	}

	return assignments;
}

Array<ArgAssignment> ReadArgAssignments(const CDFNode& settings)
{
	Array<ArgAssignment> assignments;
	const CDFNode* args = settings.GetMember("Args");

	if (args == nullptr)
	{
		for (const CDFMember& member : settings.Members)
		{
			if (member.pValue == nullptr)
			{
				continue;
			}

			args = member.pValue->Resolve().GetMember("Args");

			if (args != nullptr)
			{
				break;
			}
		}
	}

	if (args == nullptr)
	{
		return assignments;
	}

	AppendObjectAssignments(args->Resolve(), StringView(), assignments);

	return assignments;
}

Result<void> ApplyArgLayer(Span<const ArgAssignment> assignments, StringView applet_name)
{
	for (const ArgAssignment& assignment : assignments)
	{
		const StringView name = assignment.Name.View();

		if (ArgBase* arg = FindLayerArg(name, applet_name))
		{
			if (!assignment.bHasValue)
			{
				if (!arg->IsBool())
				{
					return MakeArgError(Format("Argument -{} needs a value", name).View(), applet_name);
				}

				(void)arg->SetFromString("true");
				continue;
			}

			if (!arg->SetFromString(assignment.Value.View()))
			{
				return MakeArgError(
					Format("'{}' is not a valid value for argument -{}", assignment.Value, name).View(),
					applet_name);
			}

			continue;
		}

		return MakeArgError(Format("Unknown argument -{}", name).View(), applet_name);
	}

	return {};
}

Result<void> MergeArgs(Span<const String> config_files, int argc, const char* const* argv, StringView applet_name)
{
	for (const String& path : config_files)
	{
		CR_TRY_ASSIGN(const Array<ArgAssignment> assignments, ReadConfigFile(path.View()));
		CR_TRY(ApplyArgLayer(Span<const ArgAssignment>(assignments.Data(), assignments.Size()), applet_name));
	}

	Array<String> args;

	for (int index = 1; index < argc; ++index)
	{
		args.PushBack(StringView(argv[index]));
	}

	Array<String>& positional = GetPositional();
	positional.Clear();
	const Array<ArgAssignment> assignments =
		ParseArgAssignments(Span<const String>(args.Data(), args.Size()), applet_name, positional);

	return ApplyArgLayer(Span<const ArgAssignment>(assignments.Data(), assignments.Size()), applet_name);
}

Span<const String> GetPositionalArgs()
{
	const Array<String>& positional = GetPositional();

	return Span<const String>(positional.Data(), positional.Size());
}

ArgBase* FindArg(StringView name)
{
	for (ArgBase* arg : GetArgs())
	{
		if (EqualsIgnoreAsciiCase(arg->GetName(), name))
		{
			return arg;
		}
	}

	return nullptr;
}

void DescribeArgs(StringView prefix, String& out_text)
{
	for (const ArgBase* arg : GetArgs())
	{
		const StringView name = arg->GetName();

		if (prefix.Size() > name.Size() || !EqualsIgnoreAsciiCase(name.Substring(0, prefix.Size()), prefix))
		{
			continue;
		}

		out_text.Append(Format("  -{} (default {}) : {}\n", name, arg->DefaultToString(), arg->GetHelp()).View());
	}
}

StringView GetAppletCommandName(StringView applet_name)
{
	constexpr StringView kSuffix("Applet");

	if (applet_name.Size() > kSuffix.Size() && EndsWithIgnoreAsciiCase(applet_name, kSuffix))
	{
		return applet_name.Substring(0, applet_name.Size() - kSuffix.Size());
	}

	return applet_name;
}

void DescribeAppletArgs(StringView applet_name, String& out_text)
{
	const StringView command = GetAppletCommandName(applet_name);

	for (const ArgBase* arg : GetArgs())
	{
		StringView short_name;

		if (!StripArgPrefix(arg->GetName(), applet_name, short_name) && !StripArgPrefix(arg->GetName(), command, short_name))
		{
			continue;
		}

		out_text.Append(Format("  -{} (default {}) : {}\n", short_name, arg->DefaultToString(), arg->GetHelp()).View());
	}
}

void ResetArgs()
{
	for (ArgBase* arg : GetArgs())
	{
		arg->Reset();
	}

	GetPositional().Clear();
}

} // namespace CR
