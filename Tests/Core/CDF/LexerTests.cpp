// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Bits.hpp>
#include <Core/CDF/Lexer.hpp>
#include <Core/Format.hpp>

#include <Shared/Deadline.hpp>

using namespace CR;

namespace {


TokenStream Tokenize(StringView source, ErrorList& errors)
{
	TokenStream tokens;
	Lexer(tokens, errors).Analyze(source, "main.cdf");

	return tokens;
}

} // namespace

TEST_CASE("The lexer reads HMF's tokens with their lines and columns")
{
	ErrorList errors;
	TokenStream tokens = Tokenize("Region \"Hall\" {\n  Count = 3, Scale = -1.5f\n}", errors);

	REQUIRE_FALSE(errors.HasErrors());
	REQUIRE(tokens.Size() == 11);
	CHECK(tokens.Peek(0).IsIdent("Region"));
	CHECK(tokens.Peek(1).Is(ETokenClass::String));
	CHECK(tokens.Peek(1).Value == "Hall");
	CHECK(tokens.Peek(2).Is(ETokenClass::OpenBrace));

	const Token& count = tokens.Peek(3);
	CHECK(count.IsIdent("Count"));
	CHECK(count.Location.Line == 2);
	CHECK(count.Location.Column == 3);
	CHECK(count.Location.GetFileName() == StringView("main.cdf"));

	CHECK(tokens.Peek(5).Is(ETokenClass::Integer));
	CHECK(tokens.Peek(6).Is(ETokenClass::Comma));
	CHECK(tokens.Peek(9).Is(ETokenClass::Float));
	CHECK(tokens.Peek(9).Value == "-1.5");
	CHECK(tokens.Peek(10).Is(ETokenClass::CloseBrace));
	CHECK(tokens.Peek(11).Is(ETokenClass::Empty));
}

TEST_CASE("Numbers take hex, exponents, a leading dot and a trailing f, and inf stays a name")
{
	ErrorList errors;
	TokenStream tokens = Tokenize("0x3a91f00c12d4e801 1e5 .5 -.25 7f 2 inf -0x10 4u", errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(tokens.Peek(0).Is(ETokenClass::Integer));
	CHECK(tokens.Peek(0).Value == "0x3a91f00c12d4e801");
	CHECK(tokens.Peek(1).Is(ETokenClass::Float));
	CHECK(tokens.Peek(2).Is(ETokenClass::Float));
	CHECK(tokens.Peek(2).Value == ".5");
	CHECK(tokens.Peek(3).Value == "-.25");
	CHECK(tokens.Peek(4).Is(ETokenClass::Float));
	CHECK(tokens.Peek(4).Value == "7");
	CHECK(tokens.Peek(5).Is(ETokenClass::Integer));
	CHECK(tokens.Peek(6).IsIdent("inf"));
	CHECK(tokens.Peek(7).Value == "-0x10");
	CHECK(tokens.Peek(8).Is(ETokenClass::Integer));
}

TEST_CASE("A dot and digit right after a name, number or bracket is a path step, and a float elsewhere")
{
	ErrorList errors;
	TokenStream tokens = Tokenize("$Colors.1 $A.0.x $B.0.1 $C[1].2 .5 (1,.5)", errors);

	REQUIRE_FALSE(errors.HasErrors());
	REQUIRE(tokens.Size() == 25);
	CHECK(tokens.Peek(0).IsIdent("$Colors"));
	CHECK(tokens.Peek(1).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(2).Is(ETokenClass::Integer));
	CHECK(tokens.Peek(2).Value == "1");
	CHECK(tokens.Peek(4).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(5).Is(ETokenClass::Integer));
	CHECK(tokens.Peek(6).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(7).IsIdent("x"));
	CHECK(tokens.Peek(9).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(10).Value == "0");
	CHECK(tokens.Peek(11).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(12).Is(ETokenClass::Integer));
	CHECK(tokens.Peek(12).Value == "1");
	CHECK(tokens.Peek(17).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(18).Is(ETokenClass::Integer));
	CHECK(tokens.Peek(19).Is(ETokenClass::Float));
	CHECK(tokens.Peek(19).Value == ".5");
	CHECK(tokens.Peek(23).Is(ETokenClass::Float));
	CHECK(tokens.Peek(23).Value == ".5");
}

TEST_CASE("Strings apply escapes, and comments are skipped without losing code or lines")
{
	ErrorList errors;
	TokenStream tokens = Tokenize(
		"// line\na = \"tab\\tquote\\\"\" /* one\ntwo */ b // end\n'single' $Flags.Unlit",
		errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(tokens.Peek(0).IsIdent("a"));
	CHECK(tokens.Peek(0).Location.Line == 2);
	CHECK(tokens.Peek(2).Value == "tab\tquote\"");
	CHECK(tokens.Peek(3).IsIdent("b"));
	CHECK(tokens.Peek(3).Location.Line == 3);
	CHECK(tokens.Peek(4).Value == "single");
	CHECK(tokens.Peek(5).IsIdent("$Flags"));
	CHECK(tokens.Peek(6).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(7).IsIdent("Unlit"));
}

TEST_CASE("Lexer problems name the file, line and column")
{
	ErrorList errors;
	Tokenize("a = \"open\nb = 'x\\q' @", errors);

	REQUIRE(errors.Size() == 3);
	CHECK(errors.GetErrors()[0].Line == 1);
	CHECK(errors.GetErrors()[0].Column == 5);
	const CompilerError& unexpected = errors.GetErrors()[2];
	CHECK(unexpected.Message == "Unexpected character '@'");
	CHECK(unexpected.Line == 2);
	CHECK(unexpected.Column == 11);
	CHECK(unexpected.ToString() == "main.cdf:2:11: error: Unexpected character '@'");
}

TEST_CASE("Includes splice another file in, relative to the including file, and refuse cycles")
{
	ErrorList errors;
	TokenStream tokens;

	const auto loader = [](StringView path) -> Optional<String> {
		if (path == StringView("Configs/Shared/Constants.cdf"))
		{
			return String("Unlit = 1");
		}

		if (path == StringView("Configs/Loop.cdf"))
		{
			return String("#include \"Loop.cdf\"");
		}

		return {};
	};

	Lexer(tokens, errors, loader)
		.Analyze(
			"#include \"Shared/Constants.cdf\"\nx = 2\n#include \"Missing.cdf\"\n#include \"Loop.cdf\"",
			"Configs/Main.cdf");

	REQUIRE(tokens.Size() >= 6);
	CHECK(tokens.Peek(0).IsIdent("Unlit"));
	CHECK(tokens.Peek(0).Location.GetFileName() == StringView("Configs/Shared/Constants.cdf"));
	CHECK(tokens.Peek(3).IsIdent("x"));
	CHECK(tokens.Peek(3).Location.Line == 2);

	REQUIRE(errors.Size() == 2);
	CHECK(errors.GetErrors()[0].Message == "Can't open included file \"Configs/Missing.cdf\"");
	CHECK(errors.GetErrors()[0].Line == 3);
	CHECK(errors.GetErrors()[1].Message == "\"Configs/Loop.cdf\" includes itself");
}

TEST_CASE("Include paths are normalised before the cycle check, and include depth is capped")
{
	const auto loader = [](StringView path) -> Optional<String> {
		if (path.EndsWith(StringView("Dot.cdf")))
		{
			return String("#include \"./Dot.cdf\"");
		}

		if (path.EndsWith(StringView("Up.cdf")))
		{
			return String("#include \"../Dir/Up.cdf\"");
		}

		return String("#include \"Deeper/Next.cdf\"");
	};

	ErrorList errors;
	TokenStream tokens;
	Lexer(tokens, errors, loader).Analyze("#include \"./Dot.cdf\"\n#include \"Up.cdf\"", "Dir/Main.cdf");

	REQUIRE(errors.Size() == 2);
	CHECK(errors.GetErrors()[0].Message == "\"Dir/Dot.cdf\" includes itself");
	CHECK(errors.GetErrors()[1].Message == "\"Dir/Up.cdf\" includes itself");
	CHECK(Lexer::ResolveIncludePath("Dir/Main.cdf", "/Shared/A.cdf") == "/Shared/A.cdf");
	CHECK(Lexer::ResolveIncludePath("Dir/Main.cdf", "../Shared/A.cdf") == "Shared/A.cdf");
	CHECK(Lexer::ResolveIncludePath("Dir\\Main.cdf", "Sub\\A.cdf") == "Dir/Sub/A.cdf");
	CHECK(Lexer::ResolveIncludePath("C:/Dir/Main.cdf", "../../../A.cdf") == "C:/A.cdf");
	CHECK(Lexer::ResolveIncludePath("Main.cdf", "C:/Shared/A.cdf") == "C:/Shared/A.cdf");

	ErrorList deep_errors;
	TokenStream deep_tokens;
	Lexer(deep_tokens, deep_errors, loader).Analyze("#include \"Next.cdf\"", "Main.cdf");

	REQUIRE(deep_errors.Size() == 1);
	CHECK(deep_errors.GetErrors()[0].Message.View().StartsWith(StringView("Includes nest more than")));
}

TEST_CASE("A float may end in a dot before f or an exponent, and junk after a number is an error")
{
	ErrorList errors;
	TokenStream tokens = Tokenize("1.f 1.e5 2. 3.5", errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(tokens.Peek(0).Is(ETokenClass::Float));
	CHECK(tokens.Peek(0).Value == "1.");
	CHECK(tokens.Peek(1).Is(ETokenClass::Float));
	CHECK(tokens.Peek(1).Value == "1.e5");
	CHECK(tokens.Peek(2).Is(ETokenClass::Float));
	CHECK(tokens.Peek(3).Value == "3.5");

	for (const StringView bad :
	     {StringView("0x"), StringView("0xg"), StringView("1e"), StringView("3px"), StringView("5.0u")})
	{
		ErrorList bad_errors;
		Tokenize(bad, bad_errors);
		INFO(bad.Data());
		CHECK(bad_errors.HasErrors());
	}
}

TEST_CASE("A byte order mark is skipped, and an unclosed or extensionless include behaves")
{
	ErrorList errors;
	TokenStream tokens = Tokenize("\xEF\xBB\xBFValue = 1", errors);

	REQUIRE_FALSE(errors.HasErrors());
	CHECK(tokens.Peek(0).IsIdent("Value"));
	CHECK(tokens.Peek(0).Location.Column == 1);

	const auto loader = [](StringView path) -> Optional<String> {
		if (path == StringView("Shared.cdf"))
		{
			return String("Shared = 1");
		}

		return {};
	};

	ErrorList include_errors;
	TokenStream included;
	Lexer(included, include_errors, loader).Analyze("#include \"Shared\"", "Main.cdf");
	REQUIRE_FALSE(include_errors.HasErrors());
	CHECK(included.Peek(0).IsIdent("Shared"));

	ErrorList unclosed_errors;
	TokenStream unclosed;
	Lexer(unclosed, unclosed_errors, loader).Analyze("#include \"Shared", "Main.cdf");
	REQUIRE(unclosed_errors.Size() == 1);
	CHECK(unclosed_errors.GetErrors()[0].Message == "A string is never closed");
	CHECK(unclosed.Peek(0).Is(ETokenClass::Empty));
}

TEST_CASE("A number with a bad exponent or hex digits gets one error")
{
	for (const StringView bad :
	     {StringView("1e"),
	      StringView("0xg"),
	      StringView("3E"),
	      StringView("0xzz"),
	      StringView("1e+"),
	      StringView("1e+x"),
	      StringView("2E-")})
	{
		ErrorList errors;
		TokenStream tokens = Tokenize(bad, errors);
		INFO(bad.Data());
		CHECK(errors.Size() == 1);
		CHECK(tokens.Size() == 1);
	}
}

TEST_CASE("A $ starts a name and can't sit inside one")
{
	ErrorList errors;
	TokenStream tokens = Tokenize("Foo$Bar", errors);

	REQUIRE_FALSE(errors.HasErrors());
	REQUIRE(tokens.Size() == 2);
	CHECK(tokens.Peek(0).IsIdent("Foo"));
	CHECK(tokens.Peek(1).IsIdent("$Bar"));
}

TEST_CASE("Two dots before a digit read as a dot and a float instead of stalling")
{
	ErrorList errors;
	TokenStream tokens = Tokenize("x = 1..5 a..5 ..5", errors);

	REQUIRE(tokens.Size() == 9);
	CHECK(tokens.Peek(2).Is(ETokenClass::Float));
	CHECK(tokens.Peek(2).Value == "1.");
	CHECK(tokens.Peek(3).Is(ETokenClass::Float));
	CHECK(tokens.Peek(3).Value == ".5");
	CHECK(tokens.Peek(4).IsIdent("a"));
	CHECK(tokens.Peek(5).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(6).Value == ".5");
	CHECK(tokens.Peek(7).Is(ETokenClass::Dot));
	CHECK(tokens.Peek(8).Is(ETokenClass::Float));
	CHECK(tokens.Peek(8).Value == ".5");
}

TEST_CASE("An include path that isn't valid UTF-8 gets its extension without aborting")
{
	Array<String> asked;
	const auto loader = [&asked](StringView path) -> Optional<String> {
		asked.PushBack(path);
		return {};
	};

	ErrorList errors;
	TokenStream tokens;
	Lexer(tokens, errors, loader).Analyze("#include \"\xFF\"\n#include \"Dir.v2/File\"", "Main.cdf");

	CHECK(errors.Size() == 2);
	CHECK(asked.Contains(String("Dir.v2/File.cdf")));
	CHECK_FALSE(asked.Contains(String("Dir.v2/File")));
}

TEST_CASE("Files that each include the next twice stop at the include limit")
{
	size_t loads = 0;
	const auto loader = [&loads](StringView path) -> Optional<String> {
		++loads;
		const size_t level = path.Size() - StringView("L.cdf").Size();

		if (level >= 30)
		{
			return String("x = 1");
		}

		const StringView name = StringView("LLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLL").Substring(0, level + 2);

		return Format("#include \"{}\"\n#include \"{}\"\n", name, name);
	};

	ErrorList errors;
	TokenStream tokens;
	Lexer(tokens, errors, loader).Analyze("#include \"L\"", "Main.cdf");

	CHECK(loads <= 4096);
	REQUIRE(errors.Size() == 1);
	CHECK(errors.GetErrors()[0].Message == "The document includes more than 4096 files");
}

TEST_CASE("Includes that fan out stop at the included bytes limit")
{
	String leaf;

	for (int32 line = 0; line < 100; ++line)
	{
		leaf.Append(Format("value_{} = \"a short line of included text to fill the file\"\n", line).View());
	}

	String middle;

	for (int32 include = 0; include < 64; ++include)
	{
		middle.Append(StringView("#include \"C\"\n"));
	}

	size_t loads = 0;
	const auto loader = [&](StringView path) -> Optional<String> {
		++loads;

		if (path == StringView("B.cdf"))
		{
			return middle;
		}

		return leaf;
	};

	String root;

	for (int32 include = 0; include < 64; ++include)
	{
		root.Append(StringView("#include \"B\"\n"));
	}

	const Deadline deadline(std::chrono::seconds(2));
	ErrorList errors;
	TokenStream tokens;
	Lexer(tokens, errors, loader).Analyze(root.View(), "A.cdf");

	CHECK_FALSE(deadline.Passed());
	CHECK(leaf.Size() * 64 * 64 > 4 * kMiB);
	REQUIRE(errors.Size() == 1);
	CHECK(errors.GetErrors()[0].Message == "The document's includes add up to more than 4194304 bytes");
	CHECK(loads <= 64 * 65);
}
