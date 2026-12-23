// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/ExpandCommand.hpp>

#include <Core/Format.hpp>

#include <utility>

namespace CR {

Result<Array<String>> ExpandCommand(StringView command, Span<const CommandPlaceholder> placeholders)
{
	Array<String> words;
	String word;
	bool in_word = false;
	bool quoted = false;

	for (size_t index = 0; index < command.Size(); ++index)
	{
		const char character = command[index];

		if (character == '"')
		{
			quoted = !quoted;
			in_word = true;
			continue;
		}

		if (!quoted && (character == ' ' || character == '\t'))
		{
			if (in_word)
			{
				words.PushBack(std::move(word));
				word = String();
				in_word = false;
			}

			continue;
		}

		if (character == '{')
		{
			const StringView rest = command.Substring(index);

			bool replaced = false;

			for (const CommandPlaceholder& placeholder : placeholders)
			{
				if (rest.StartsWith(placeholder.Name))
				{
					word.Append(placeholder.Value);
					index += placeholder.Name.Size() - 1;
					replaced = true;
					break;
				}
			}

			if (replaced)
			{
				in_word = true;
				continue;
			}
		}

		word.Append(character);
		in_word = true;
	}

	if (quoted)
	{
		return CR_MAKE_ERROR("The command '{}' has an unclosed quote", command);
	}

	if (in_word)
	{
		words.PushBack(std::move(word));
	}

	if (words.IsEmpty())
	{
		return CR_MAKE_ERROR("The command is empty");
	}

	return words;
}

} // namespace CR
