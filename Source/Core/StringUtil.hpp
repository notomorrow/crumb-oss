#pragma once

#include <Core/Containers/StringView.hpp>
#include <Core/Containers/String.hpp>

namespace CR {
	
String ToUpperAscii(StringView view);
String ToLowerAscii(StringView view);
	
}