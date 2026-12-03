#pragma once

#include <string>
#include <string_view>
#include <vector>

// One row per accepted device root. Every module that owns roots keeps its own
// table of these and dispatches through it, and the script checker builds its
// "did you mean" hints from the same rows, so a root cannot be added in one
// place and forgotten in the other.
struct DeviceRootName {
    const char* name;     // lowercase root, as the lexer produces it
    const char* display;  // usual spelling shown in hints
    bool indexed;         // also accepts the name followed by a number
    bool ignoresUnderscore = false;  // the owning device strips '_' from roots
};

namespace deviceRoots {

// Every root the devices accept, in registration order.
const std::vector<DeviceRootName>& entries();
const std::vector<std::string>& hintNames();
bool isRoot(std::string_view name);  // exact, or name plus digits when indexed

// A root's index suffix: one or more decimal digits and nothing else.
inline bool hasIndexSuffix(std::string_view suffix) {
    if (suffix.empty()) return false;
    for (char c : suffix) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

}  // namespace deviceRoots
