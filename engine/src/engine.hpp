// ShizukaProtect - engine facade.
// A single string-in / JSON-out entry point shared by the CLI bridge and the Android JNI layer.
// Operations: status, compile, restore, extract, info, check, inspect.
#pragma once

#include <string>

namespace shz {

std::string engineCall(const std::string& op, const std::string& name, const std::string& data, const std::string& optsJson);

}
