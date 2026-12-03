#pragma once

#include "Ast.h"
#include "Value.h"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class DeviceBus;
class Vm;

// The functions the Vm knows, in one place. The Vm dispatches through this
// table and the script checker builds its "did you mean" hints from it, so a
// function cannot be added to one and forgotten in the other. This includes
// names that only exist as assignment targets (Toggle).
namespace builtins {

struct Args {
    Vm& vm;
    const CallExpr& call;  // call.name is the lowercase dispatch key, also for aliases
    DeviceBus& bus;

    Value arg(size_t i) const;  // evaluated argument, null when missing
    size_t size() const { return call.args.size(); }
};

using Handler = std::function<Value(const Args&)>;

struct Entry {
    const char* name;     // lowercase dispatch key, as the lexer produces it
    const char* display;  // usual spelling shown in hints
    Handler handler;
    // Paren-less statement form: -1 requires parentheses, 0 is the name alone,
    // 1 is the name plus the rest of the line as one argument.
    int parenlessArgs = -1;
    // No handler: the name is only meaningful as an assignment target.
    bool assignmentOnly = false;
    // First argument is a spoken phrase the script listens for; the Vm collects
    // these before running so the grammar can pre-register them.
    bool speechPhrase = false;
};

const std::vector<Entry>& entries();
const Entry* find(std::string_view name);
// Display spellings of every function, in table order, for suggestions.
const std::vector<std::string>& hintNames();

}  // namespace builtins
