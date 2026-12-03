#include "ScriptCheck.h"

#include "Builtins.h"
#include "devices/DeviceBus.h"
#include "devices/DeviceRoots.h"
#include "devices/KeyboardDevice.h"
#include "devices/SpeechDevice.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int editDistance(const std::string& a, const std::string& b) {
    const size_t n = a.size(), m = b.size();
    std::vector<int> prev(m + 1), cur(m + 1);
    for (size_t j = 0; j <= m; ++j) prev[j] = static_cast<int>(j);
    for (size_t i = 1; i <= n; ++i) {
        cur[0] = static_cast<int>(i);
        for (size_t j = 1; j <= m; ++j) {
            const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        prev.swap(cur);
    }
    return prev[m];
}

std::string suggest(const std::string& got, const std::vector<std::string>& candidates) {
    const std::string g = lower(got);
    std::string best;
    int bestDist = 1000;
    for (const auto& c : candidates) {
        const int d = editDistance(g, lower(c));
        if (d < bestDist) {
            bestDist = d;
            best = c;
        }
    }
    if (best.empty()) return {};
    const int limit = std::max(1, static_cast<int>(std::ceil(std::max(g.size(), best.size()) / 3.0)));
    if (bestDist == 0 || bestDist > std::max(2, limit)) return {};
    return best;
}

const std::vector<std::string>& knownDevices() {
    static const std::vector<std::string> devices = [] {
        std::vector<std::string> names = deviceRoots::hintNames();
        for (const auto& global : DeviceBus::globalNames()) names.push_back(global.display);
        return names;
    }();
    return devices;
}

bool isDeviceRoot(const std::string& rootRaw) {
    const std::string root = lower(rootRaw);
    return !root.empty() && deviceRoots::isRoot(root);
}

ParseError makeError(int line, int column, const std::string& spell, const std::string& message) {
    return {line, column, std::max(1, static_cast<int>(spell.size())), message};
}

void reportUnknownDevice(const NameExpr* name, std::vector<ParseError>& out) {
    std::string msg = "Unknown device \"" + name->name + "\"";
    const std::string hint = suggest(name->name, knownDevices());
    if (!hint.empty()) msg += " (did you mean " + hint + "?)";
    out.push_back(makeError(name->line, name->column, name->name, msg));
}

void checkExpr(const Expr* expr, std::vector<ParseError>& out);
void checkStmt(const Stmt* stmt, std::vector<ParseError>& out);
void checkMember(const MemberExpr* mem, std::vector<ParseError>& out, bool asTarget = false);
void checkKeyChord(const Expr* expr, std::vector<ParseError>& out, bool asTarget = false);

bool isKeyboardRoot(const std::string& rootRaw) {
    const std::string root = lower(rootRaw);
    if (root == "key" || root == "keyboard") return true;
    if (root.rfind("keyboard", 0) == 0) return deviceRoots::hasIndexSuffix(root.substr(8));
    if (root.rfind("key", 0) == 0) return deviceRoots::hasIndexSuffix(root.substr(3));
    return false;
}

bool hasKeyboardMember(const Expr* expr) {
    if (!expr) return false;
    if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        const Expr* root = mem;
        while (auto* inner = dynamic_cast<const MemberExpr*>(root)) root = inner->object.get();
        if (auto* name = dynamic_cast<const NameExpr*>(root)) return isKeyboardRoot(name->name);
        return false;
    }
    if (auto* bin = dynamic_cast<const BinaryExpr*>(expr);
        bin && (bin->op == "+" || bin->op == "and")) {
        return hasKeyboardMember(bin->left.get()) || hasKeyboardMember(bin->right.get());
    }
    return false;
}

void checkCall(const CallExpr* call, std::vector<ParseError>& out) {
    if (!call) return;
    const bool keyTargetCall =
        call->name == "press" || call->name == "release" || call->name == "swallow";
    for (const auto& a : call->args) {
        if (keyTargetCall) checkKeyChord(a.get(), out);
        else checkExpr(a.get(), out);
    }

    if (call->object) {
        // The Vm ignores the called object and dispatches the name as a builtin,
        // so only its root has to look like a device; its member path is not read.
        const Expr* root = call->object.get();
        while (auto* inner = dynamic_cast<const MemberExpr*>(root)) root = inner->object.get();
        if (auto* name = dynamic_cast<const NameExpr*>(root)) {
            if (!isDeviceRoot(name->name) && !KeyboardDevice::isKnownKey(lower(name->name))) {
                reportUnknownDevice(name, out);
                return;
            }
        } else {
            checkExpr(root, out);
        }
    }

    if (builtins::find(call->name) == nullptr) {
        std::string msg = "Unknown function \"" + call->name + "\"";
        const std::string hint = suggest(call->name, builtins::hintNames());
        if (!hint.empty()) msg += " (did you mean " + hint + "?)";
        out.push_back(makeError(call->line, call->column, call->name, msg));
    }
}

// A property read or write: the object must be a device, and speech members
// must be in that object's scope (Speech.Text vs Microphone.Text).
void checkMember(const MemberExpr* mem, std::vector<ParseError>& out, bool asTarget) {
    if (!mem) return;
    // Walk the whole chain once: Speech.Sam.Text is a single voice-text path,
    // not a checkable "Sam" property followed by a "Text" property.
    std::vector<const MemberExpr*> chain;
    const Expr* root = mem;
    while (auto* inner = dynamic_cast<const MemberExpr*>(root)) {
        chain.push_back(inner);
        root = inner->object.get();
    }
    checkExpr(root, out);
    auto* name = dynamic_cast<const NameExpr*>(root);
    if (!name) return;
    if (!isDeviceRoot(name->name)) {
        reportUnknownDevice(name, out);
        return;
    }

    std::string path;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (!path.empty()) path.push_back('.');
        path += (*it)->name;
    }
    if (isKeyboardRoot(name->name)) {
        const auto access = KeyboardDevice::propertyAccess(path);
        if (access != KeyboardDevice::PropertyAccess::Unknown) {
            if (asTarget && access == KeyboardDevice::PropertyAccess::ReadOnly) {
                out.push_back(makeError(mem->line, mem->column, path,
                                        "Keyboard." + path + " is read-only"));
            }
            return;
        }
        if (!KeyboardDevice::isKnownKey(lower(path))) {
            out.push_back(makeError(mem->line, mem->column, path, "Unknown key \"" + path + "\""));
        }
        return;
    }
    if (!SpeechDevice::isObject(name->name)) return;
    if (SpeechDevice::isMember(name->name, path)) return;

    std::string msg = "Unknown " + name->name + " property \"" + path + "\"";
    const std::string hint = suggest(mem->name, SpeechDevice::memberNames(name->name));
    if (!hint.empty()) msg += " (did you mean " + hint + "?)";
    out.push_back(makeError(mem->line, mem->column, mem->name, msg));
}

void checkKeyChord(const Expr* expr, std::vector<ParseError>& out, bool asTarget) {
    if (!expr) return;
    if (auto* bin = dynamic_cast<const BinaryExpr*>(expr);
        bin && (bin->op == "+" || bin->op == "and")) {
        checkKeyChord(bin->left.get(), out, asTarget);
        checkKeyChord(bin->right.get(), out, asTarget);
        return;
    }
    if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        checkMember(mem, out, asTarget);
        return;
    }
    if (auto* name = dynamic_cast<const NameExpr*>(expr)) {
        if (KeyboardDevice::isKnownKey(lower(name->name))) return;
        out.push_back(makeError(name->line, name->column, name->name,
                                "Unknown key \"" + name->name + "\""));
        return;
    }
    checkExpr(expr, out);
}

void checkPathExpr(const Expr* expr, std::vector<ParseError>& out, bool asTarget) {
    if (!expr) return;
    if (auto* bin = dynamic_cast<const BinaryExpr*>(expr);
        bin && (bin->op == "+" || bin->op == "and") && hasKeyboardMember(expr)) {
        checkKeyChord(expr, out, asTarget);
        return;
    }
    if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
        // Assignment-only names take a list of targets: toggle(key.x) = ...
        const builtins::Entry* entry = builtins::find(call->name);
        if (entry && entry->assignmentOnly) {
            for (const auto& a : call->args) checkPathExpr(a.get(), out, true);
            return;
        }
        checkCall(call, out);
        return;
    }
    if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        checkMember(mem, out, asTarget);
        return;
    }
    if (auto* name = dynamic_cast<const NameExpr*>(expr)) {
        const std::string n = lower(name->name);
        if (DeviceBus::isGlobal(n)) return;
        if (isDeviceRoot(n)) return;
        if (KeyboardDevice::isKnownKey(n)) return;
        // Bare unknown names as assignment targets are often typos for Key.*
        if (asTarget) {
            std::string msg = "Unknown name \"" + name->name + "\"";
            const std::string hint = suggest(name->name, knownDevices());
            if (!hint.empty()) msg += " (did you mean " + hint + "?)";
            else msg += " (key names are Key." + name->name + " or just " + name->name + " if it is a key)";
            // Only flag if it looks like a device typo; bare made-up vars are uncommon without var.
            if (!hint.empty()) out.push_back(makeError(name->line, name->column, name->name, msg));
        }
        return;
    }
    checkExpr(expr, out);
}

void checkExpr(const Expr* expr, std::vector<ParseError>& out) {
    if (!expr) return;
    if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
        checkCall(call, out);
        return;
    }
    if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        checkMember(mem, out);
        return;
    }
    if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        checkExpr(un->inner.get(), out);
        return;
    }
    if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        checkExpr(bin->left.get(), out);
        checkExpr(bin->right.get(), out);
        return;
    }
    if (auto* bet = dynamic_cast<const BetweenExpr*>(expr)) {
        checkExpr(bet->low.get(), out);
        checkExpr(bet->mid.get(), out);
        checkExpr(bet->high.get(), out);
        return;
    }
    if (auto* arr = dynamic_cast<const ArrayExpr*>(expr)) {
        for (const auto& e : arr->elements) checkExpr(e.get(), out);
        return;
    }
}

void checkStmt(const Stmt* stmt, std::vector<ParseError>& out) {
    if (!stmt) return;
    if (auto* as = dynamic_cast<const AssignStmt*>(stmt)) {
        checkPathExpr(as->target.get(), out, true);
        checkExpr(as->value.get(), out);
        return;
    }
    if (auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
        checkExpr(es->expr.get(), out);
        return;
    }
    if (auto* block = dynamic_cast<const BlockStmt*>(stmt)) {
        for (const auto& s : block->statements) checkStmt(s.get(), out);
        return;
    }
    if (auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
        checkExpr(ifs->condition.get(), out);
        for (const auto& s : ifs->thenBody) checkStmt(s.get(), out);
        for (const auto& s : ifs->elseBody) checkStmt(s.get(), out);
        return;
    }
    if (auto* wait = dynamic_cast<const WaitStmt*>(stmt)) {
        checkExpr(wait->duration.get(), out);
        return;
    }
    if (auto* inc = dynamic_cast<const IncrementStmt*>(stmt)) {
        checkPathExpr(inc->target.get(), out, true);
        return;
    }
    if (auto* wh = dynamic_cast<const WhileStmt*>(stmt)) {
        checkExpr(wh->condition.get(), out);
        for (const auto& s : wh->body) checkStmt(s.get(), out);
        return;
    }
    if (auto* fr = dynamic_cast<const ForStmt*>(stmt)) {
        checkStmt(fr->init.get(), out);
        checkExpr(fr->condition.get(), out);
        checkStmt(fr->increment.get(), out);
        for (const auto& s : fr->body) checkStmt(s.get(), out);
        return;
    }
}

}  // namespace

std::vector<ParseError> checkScriptNames(const Program& program) {
    std::vector<ParseError> out;
    for (const auto& s : program.statements) checkStmt(s.get(), out);
    return out;
}

std::vector<ParseError> validateScript(const Program& program) {
    std::vector<ParseError> out = program.errors;
    const auto names = checkScriptNames(program);
    out.insert(out.end(), names.begin(), names.end());
    return out;
}
