// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/CDF/CDFDocument.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>
#include <Core/Result.hpp>

#include <utility>

namespace CR::PancakeDetail {

template <typename... Args>
Error MakeLocatedError(const SourceLocation& location, std::format_string<Args...> format, Args&&... args)
{
	return Error(Format(
		"{}:{}:{}: error: {}",
		location.GetFileName(),
		location.Line,
		location.Column,
		Format(format, std::forward<Args>(args)...)));
}

Result<CDFDocument> ReadObjectDocument(StringView text, StringView file_name, StringView object_name);

const CDFNode& GetDocumentObject(const CDFDocument& document);

Result<String> ReadText(const CDFMember& member);
Result<uint64> ReadNumber(const CDFMember& member);
Result<Array<String>> ReadTextList(const CDFMember& member);

Result<String> ReadRelativePath(const CDFMember& member);

} // namespace CR::PancakeDetail
