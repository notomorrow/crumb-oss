#include <Core/StringUtil.hpp>

#include <cctype>

namespace CR {

String ToUpperAscii(StringView view)
{
	const size_t view_size = view.Size();

	String upper;
	upper.Resize(view_size + 1);
	
	for (size_t index = 0; index < view_size; ++index)
	{
		char ch = view[index];
		upper[index] = toupper(ch);
	}
	
	upper[view_size] = '\0';
	
	return upper;
}
	
String ToLowerAscii(StringView view)
{
	const size_t view_size = view.Size();
	
	String lower;
	lower.Resize(view_size + 1);
	
	for (size_t index = 0; index < view_size; ++index)
	{
		char ch = view[index];
		lower[index] = tolower(ch);
	}
	
	lower[view_size] = '\0';
	
	return lower;
}
	
}