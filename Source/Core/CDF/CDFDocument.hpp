// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/CDF/CDFNode.hpp>
#include <Core/CDF/CompilerError.hpp>
#include <Core/CDF/Lexer.hpp>
#include <Core/CDF/Token.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Containers/String.hpp>

namespace CR {

struct CDFTypeVersion
{
	String TypeName;
	uint32 Version = 0;
};

struct CDFDocument
{
	uint32 FormatVersion = 0;
	Array<CDFTypeVersion> TypeVersions;
	CDFNode Root;
	TokenStream Tokens;

	size_t CopiedNodes = 0;

	uint32 GetTypeVersion(StringView type_name) const;

	CDFNode* GetFirstObject();
};

class DocumentReader
{
public:
	DocumentReader(TokenStream& token_stream, ErrorList& error_list)
		: mTokenStream(token_stream), mErrorList(error_list)
	{
	}

	void ReadDocument(CDFDocument& out_document);

private:
	bool IsHeaderStart() const;
	void ReadHeader();
	bool ReadVersion(const Token& token, uint32& out_version);
	void MergeTypeVersion(const Token& name, uint32 version);
	void ReadBody(CDFNode& object, bool top_level);
	bool ReadEntry(CDFNode& object);
	bool EnterNesting();
	bool ReadValue(CDFNode& out_value);
	bool ReadExpression(CDFNode& out_value);
	bool ReadTerm(CDFNode& out_value);
	bool ReadNegated(CDFNode& out_value);
	bool ReadTypedObject(CDFNode& out_value);
	bool ReadList(CDFNode& out_value, ETokenClass close, ECDFNodeType type);
	bool ReadReference(CDFNode& out_value);
	bool IsTypedObjectStart() const;
	bool IsEntryStart() const;
	void SkipToNextEntry();
	bool Expect(ETokenClass token_class, StringView what);

	TokenStream& mTokenStream;
	ErrorList& mErrorList;
	CDFDocument* mpDocument = nullptr;
	int32 mDepth = 0;

	bool mbInList = false;
};

class ReferenceResolver
{
public:
	static constexpr size_t kMaxCopiedNodes = size_t(1) << 18;

	ReferenceResolver(CDFNode& root, ErrorList& error_list);

	ReferenceResolver(CDFNode& upgraded_root, const CDFDocument& document, ErrorList& error_list);

	ReferenceResolver(const ReferenceResolver&) = delete;
	ReferenceResolver& operator=(const ReferenceResolver&) = delete;

	bool ResolveChildren(CDFNode& node);

	void ResolveReferencesInUpgradedObjects(CDFNode& node);

	CR_FORCEINLINE size_t GetCopiedNodes() const
	{
		return mCopiedNodes;
	}

private:
	bool ResolveNode(CDFNode& node);
	bool ResolveReference(CDFNode& node);
	bool CopyReferencedValue(CDFNode& reference, const CDFNode& target);
	void UnresolveReferencesInUpgradedObjects(CDFNode& node, bool upgraded);
	void DropCopy(CDFNode& reference);
	bool NamesUpgraded(const CDFNode& reference);
	bool FindNamesUpgraded(const CDFNode& reference);
	const CDFNode* FollowUnchanged(const CDFNode& node, bool& out_changed);
	void MarkFailed(CDFNode& reference);
	bool WalkPath(StringView path, CDFNode*& out_target);
	const CDFNode* FindPathInOriginalDocument(StringView path) const;

	template <typename... Args>
	void Report(const SourceLocation& location, std::format_string<Args...> format, Args&&... args)
	{
		mErrorList.Add(mLevel, location, format, std::forward<Args>(args)...);
	}

	CDFNode& mRoot;
	const CDFNode* mpWrittenRoot = nullptr;
	ErrorList& mErrorList;
	EErrorLevel mLevel = EErrorLevel::Error;
	Array<const CDFNode*> mResolving;
	HashSet<const CDFNode*> mFailed;
	HashSet<const CDFNode*> mPending;

	HashMap<const CDFNode*, bool> mNamesUpgraded;
	Array<CDFNode*> mPendingOrder;
	size_t mCopiedNodes = 0;
};

void ResolveReferences(CDFDocument& document, ErrorList& error_list);

CDFDocument ReadCDFDocument(
	StringView source,
	StringView file_name,
	ErrorList& error_list,
	CDFIncludeLoader include_loader = nullptr);

String WriteCDFDocument(const CDFDocument& document);

} // namespace CR
