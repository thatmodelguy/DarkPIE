#include "Vm.h"

#include "devices/DeviceBus.h"
#include "devices/GameControllers.h"
#include "devices/KeyboardDevice.h"
#include "devices/MouseDevice.h"
#include "devices/SpeechDevice.h"

#include <Windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>

namespace {
Value combineValues(const Value& l, const Value& r, const std::string& op) {
    const bool vec = l.kind == ValueKind::Vector || r.kind == ValueKind::Vector;
    if (vec) {
        auto a = l.asVector();
        auto b = r.asVector();
        if (op == "+" || op == "-") {
            const size_t n = std::max(a.size(), b.size());
            a.resize(n, 0);
            b.resize(n, 0);
            std::vector<double> out(n);
            for (size_t i = 0; i < n; ++i) out[i] = (op == "+") ? a[i] + b[i] : a[i] - b[i];
            auto v = Value::vector(std::move(out), l.unit.empty() ? r.unit : l.unit);
            return v;
        }
        if (op == "*") {
            if (l.kind == ValueKind::Vector && r.kind != ValueKind::Vector) {
                double s = r.asNumber();
                for (double& x : a) x *= s;
                return Value::vector(std::move(a), l.unit);
            }
            if (r.kind == ValueKind::Vector && l.kind != ValueKind::Vector) {
                double s = l.asNumber();
                for (double& x : b) x *= s;
                return Value::vector(std::move(b), r.unit);
            }
            const size_t n = std::min(a.size(), b.size());
            std::vector<double> out(n);
            for (size_t i = 0; i < n; ++i) out[i] = a[i] * b[i];
            return Value::vector(std::move(out), l.unit);
        }
        if (op == "/") {
            std::string u = l.unit;
            if (r.unit == "s" && u.find('/') == std::string::npos)
                u = (u.empty() ? "mickeys" : u) + "/s";
            if (r.kind != ValueKind::Vector) {
                double s = r.asNumber();
                if (s == 0) return Value::vector(std::vector<double>(a.size(), 0), u);
                for (double& x : a) x /= s;
                return Value::vector(std::move(a), u);
            }
            const size_t n = std::min(a.size(), b.size());
            std::vector<double> out(n);
            for (size_t i = 0; i < n; ++i) out[i] = b[i] == 0 ? 0 : a[i] / b[i];
            return Value::vector(std::move(out), u);
        }
    }
    auto tagged = [&](double n) {
        std::string u = l.unit.empty() ? r.unit : l.unit;
        if (op == "/" && (r.unit == "s") && u.find('/') == std::string::npos)
            u = (u.empty() ? "mickeys" : u) + "/s";
        return Value::number(n, u);
    };
    if (op == "+") {
        if (l.kind == ValueKind::String || r.kind == ValueKind::String)
            return Value::string(l.asString() + r.asString());
        return tagged(l.asNumber() + r.asNumber());
    }
    if (op == "-") return tagged(l.asNumber() - r.asNumber());
    if (op == "*") return tagged(l.asNumber() * r.asNumber());
    if (op == "/") {
        double d = r.asNumber();
        return tagged(d == 0 ? 0 : l.asNumber() / d);
    }
    return Value::null();
}

Value convertUnit(Value v, const std::string& target, double dpi) {
    if (target.empty()) return v;
    auto conv = [&](double n) {
        const std::string& from = v.unit;
        if (from == target) return n;
        if (target == "in" && (from == "mickeys" || from.empty())) return n / dpi;
        if (target == "mickeys" && from == "in") return n * dpi;
        if (target == "px" && (from == "mickeys" || from.empty() || from == "px")) return n;
        if (target == "px" && from == "in") return n * dpi;
        if (target == "in" && from == "px") return n / dpi;
        if (target == "in/s" && (from == "mickeys/s" || from == "mickeys" || from.empty())) return n / dpi;
        if (target == "in/s" && from == "px/s") return n / dpi;
        if (target == "px/s" && (from == "mickeys/s" || from == "mickeys" || from.empty())) return n;
        return n;
    };
    if (v.kind == ValueKind::Vector) {
        for (double& x : v.vec) x = conv(x);
        v.unit = target;
        return v;
    }
    return Value::number(conv(v.asNumber()), target);
}
}

void Vm::load(Program program) {
    program_ = std::move(program);
    reset();
}

void Vm::reset() {
    error_.clear();
    errorLine_ = 0;
    lastAssigned_.clear();
    seqPc_.clear();
    waitUntil_.clear();
    seqActive_.clear();
    keepDownUntil_.clear();
    toggleWasOn_.clear();
    deltaPrev_.clear();
    deltaHasPrev_.clear();
    smoothHist_.clear();
    edgePrev_.clear();
    heldSince_.clear();
    lastClickAt_.clear();
}

std::chrono::steady_clock::time_point Vm::now() const {
    if (useFakeNow_) return now_;
    return std::chrono::steady_clock::now();
}

std::string Vm::targetPath(const Expr& expr, DeviceBus& bus) {
    if (auto* name = dynamic_cast<const NameExpr*>(&expr)) return name->name;
    if (auto* mem = dynamic_cast<const MemberExpr*>(&expr)) {
        std::string obj = targetPath(*mem->object, bus);
        if (obj.empty()) return mem->name;
        return obj + "." + mem->name;
    }
    if (auto* bin = dynamic_cast<const BinaryExpr*>(&expr); bin && (bin->op == "+" || bin->op == "and")) {
        return targetPath(*bin->left, bus) + "+" + targetPath(*bin->right, bus);
    }
    return eval(expr, bus).asString();
}

Value Vm::eval(const Expr& expr, DeviceBus& bus) {
    if (auto* lit = dynamic_cast<const LiteralExpr*>(&expr)) return lit->value;
    if (auto* name = dynamic_cast<const NameExpr*>(&expr)) return bus.get(name->name);
    if (auto* mem = dynamic_cast<const MemberExpr*>(&expr)) {
        return bus.get(targetPath(*mem, bus));
    }
    if (auto* bet = dynamic_cast<const BetweenExpr*>(&expr)) {
        Value lo = eval(*bet->low, bus);
        Value mid = eval(*bet->mid, bus);
        Value hi = eval(*bet->high, bus);
        auto cmp = [](const std::string& op, double a, double b) {
            if (op == "<") return a < b;
            if (op == ">") return a > b;
            if (op == "<=") return a <= b;
            if (op == ">=") return a >= b;
            return false;
        };
        return Value::boolean(cmp(bet->opLo, lo.asNumber(), mid.asNumber()) &&
                              cmp(bet->opHi, mid.asNumber(), hi.asNumber()));
    }
    if (auto* un = dynamic_cast<const UnaryExpr*>(&expr)) {
        Value inner = eval(*un->inner, bus);
        if (un->op == "not" || un->op == "!") return Value::boolean(!inner.isTruthy());
        if (un->op == "-") {
            if (inner.kind == ValueKind::Vector) {
                auto v = inner.vec;
                for (double& x : v) x = -x;
                return Value::vector(std::move(v), inner.unit);
            }
            return Value::number(-inner.asNumber(), inner.unit);
        }
        if (un->op == "%") return Value::number(inner.asNumber() / 100.0, inner.unit);
        if (un->op == "abs") {
            if (inner.kind == ValueKind::Vector) {
                double s = 0;
                for (double x : inner.vec) s += x * x;
                return Value::number(std::sqrt(s), inner.unit);
            }
            return Value::number(std::fabs(inner.asNumber()), inner.unit);
        }
        if (un->op.rfind("in:", 0) == 0) {
            double dpi = bus.get("pie.mousedpi").asNumber();
            if (dpi <= 0) dpi = 400;
            return convertUnit(inner, un->op.substr(3), dpi);
        }
        if (un->op.rfind("as:", 0) == 0) {
            inner.unit = un->op.substr(3);
            return inner;
        }
        return inner;
    }
    if (auto* arr = dynamic_cast<const ArrayExpr*>(&expr)) {
        std::vector<double> xs;
        xs.reserve(arr->elements.size());
        for (const auto& e : arr->elements) xs.push_back(e ? eval(*e, bus).asNumber() : 0);
        return Value::vector(std::move(xs));
    }
    if (auto* bin = dynamic_cast<const BinaryExpr*>(&expr)) {
        if (bin->op == "or") {
            Value l = eval(*bin->left, bus);
            if (l.isTruthy()) return Value::boolean(true);
            return Value::boolean(eval(*bin->right, bus).isTruthy());
        }
        if (bin->op == "and") {
            Value l = eval(*bin->left, bus);
            if (!l.isTruthy()) return Value::boolean(false);
            return Value::boolean(eval(*bin->right, bus).isTruthy());
        }
        if (bin->op == "xor") {
            bool l = eval(*bin->left, bus).isTruthy();
            bool r = eval(*bin->right, bus).isTruthy();
            return Value::boolean(l != r);
        }
        if (bin->op == "neither") {
            return Value::boolean(!eval(*bin->left, bus).isTruthy() && !eval(*bin->right, bus).isTruthy());
        }
        Value l = eval(*bin->left, bus);
        Value r = eval(*bin->right, bus);
        if (bin->op == "+" || bin->op == "-" || bin->op == "*" || bin->op == "/")
            return combineValues(l, r, bin->op);
        if (bin->op == "%of") return Value::number(l.asNumber() / 100.0 * r.asNumber());
        if (bin->op == "mod") {
            double d = r.asNumber();
            return Value::number(d == 0 ? 0 : std::fmod(l.asNumber(), d), l.unit);
        }
        if (bin->op == "div") {
            double d = r.asNumber();
            return Value::number(d == 0 ? 0 : std::trunc(l.asNumber() / d), l.unit);
        }
        if (bin->op == "&")
            return Value::number(static_cast<double>(static_cast<long long>(l.asNumber()) &
                                                     static_cast<long long>(r.asNumber())));
        if (bin->op == "^") return Value::number(std::pow(l.asNumber(), r.asNumber()), l.unit);
        if (bin->op == "shl")
            return Value::number(l.asNumber() * std::pow(2.0, r.asNumber()), l.unit);
        if (bin->op == "shr")
            return Value::number(std::trunc(l.asNumber() / std::pow(2.0, r.asNumber())), l.unit);
        if (bin->op == "~=") {
            if (l.kind == ValueKind::String || r.kind == ValueKind::String) {
                auto trimLower = [](std::string s) {
                    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
                    while (!s.empty() && s.back() == ' ') s.pop_back();
                    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    return s;
                };
                return Value::boolean(trimLower(l.asString()) == trimLower(r.asString()));
            }
            double eps = bus.get("pie.epsilon").asNumber();
            if (eps <= 0) eps = 1e-4;
            return Value::boolean(std::fabs(l.asNumber() - r.asNumber()) <= eps);
        }
        if (bin->op == "=" || bin->op == "==") return Value::boolean(l.equals(r));
        if (bin->op == "<>" || bin->op == "!=") return Value::boolean(!l.equals(r));
        if (bin->op == "<") return Value::boolean(l.asNumber() < r.asNumber());
        if (bin->op == ">") return Value::boolean(l.asNumber() > r.asNumber());
        if (bin->op == "<=") return Value::boolean(l.asNumber() <= r.asNumber());
        if (bin->op == ">=") return Value::boolean(l.asNumber() >= r.asNumber());
    }
    if (auto* call = dynamic_cast<const CallExpr*>(&expr)) {
        const builtins::Entry* entry = builtins::find(call->name);
        if (!entry || !entry->handler) {
            bus.warn("fn:" + call->name, "Unknown function '" + call->name + "'.");
            return Value::boolean(false);
        }
        return entry->handler(builtins::Args{*this, *call, bus});
    }
    return Value::null();
}

void Vm::assign(const Expr& target, const Value& value, DeviceBus& bus, bool force) {
    // mouse.leftbutton+mouse.rightbutton (and key chords written the same way)
    // must hold each side; concatenating into one path silently failed for mouse.
    if (auto* bin = dynamic_cast<const BinaryExpr*>(&target); bin && (bin->op == "+" || bin->op == "and")) {
        assign(*bin->left, value, bus, force);
        assign(*bin->right, value, bus, force);
        return;
    }
    if (auto* call = dynamic_cast<const CallExpr*>(&target); call && !call->args.empty()) {
        const builtins::Entry* entry = builtins::find(call->name);
        if (entry && entry->assignmentOnly) {
            // Flips once each time the condition turns on, starting from the
            // target's real state, so another line releasing it is respected.
            const bool on = value.isTruthy();
            bool& wasOn = toggleWasOn_[call];
            const bool rising = on && !wasOn;
            wasOn = on;
            if (!rising) return;
            std::function<void(const Expr&)> flip = [&](const Expr& leaf) {
                if (auto* bin = dynamic_cast<const BinaryExpr*>(&leaf);
                    bin && (bin->op == "+" || bin->op == "and")) {
                    flip(*bin->left);
                    flip(*bin->right);
                    return;
                }
                const std::string path = targetPath(leaf, bus);
                bus.set(path, Value::boolean(!bus.get(path).isTruthy()), true);
            };
            flip(*call->args[0]);
            return;
        }
    }
    bus.set(targetPath(target, bus), value, force);
}

Vm::Flow Vm::execList(const std::vector<StmtPtr>& list, DeviceBus& bus, bool inIf) {
    for (const auto& s : list) {
        if (!s) continue;
        Flow f = exec(*s, bus, inIf);
        if (f == Flow::SkipRest) return Flow::SkipRest;
    }
    return Flow::Next;
}

Vm::Flow Vm::exec(const Stmt& stmt, DeviceBus& bus, bool inIf) {
    if (auto* as = dynamic_cast<const AssignStmt*>(&stmt)) {
        Value v = eval(*as->value, bus);
        const bool compound = as->op == AssignOp::PlusEqual || as->op == AssignOp::MinusEqual ||
                              as->op == AssignOp::StarEqual || as->op == AssignOp::SlashEqual;
        if (compound) {
            Value cur = eval(*as->target, bus);
            std::string op = "+";
            if (as->op == AssignOp::MinusEqual) op = "-";
            else if (as->op == AssignOp::StarEqual) op = "*";
            else if (as->op == AssignOp::SlashEqual) op = "/";
            v = combineValues(cur, v, op);
        }
        bool force = inIf || compound;
        if (!force) {
            auto it = lastAssigned_.find(as->id);
            if (it != lastAssigned_.end() && it->second.equals(v)) return Flow::Next;
            lastAssigned_[as->id] = v;
        }
        assign(*as->target, v, bus, force);
        return Flow::Next;
    }
    if (auto* inc = dynamic_cast<const IncrementStmt*>(&stmt)) {
        std::string path = targetPath(*inc->target, bus);
        bus.set(path, Value::number(bus.get(path).asNumber() + inc->delta), true);
        return Flow::Next;
    }
    if (auto* es = dynamic_cast<const ExprStmt*>(&stmt)) {
        eval(*es->expr, bus);
        return Flow::Next;
    }
    if (auto* block = dynamic_cast<const BlockStmt*>(&stmt)) {
        return execList(block->statements, bus, inIf);
    }
    if (auto* wait = dynamic_cast<const WaitStmt*>(&stmt)) {
        double amount = eval(*wait->duration, bus).asNumber();
        std::string unit = wait->unit;
        for (char& c : unit) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        double seconds = amount; // GlovePIE wait is seconds unless a unit is given
        if (unit == "ms" || unit == "millisecond" || unit == "milliseconds") seconds = amount / 1000.0;
        else if (unit == "minute" || unit == "minutes") seconds = amount * 60.0;
        else if (unit == "hour" || unit == "hours") seconds = amount * 3600.0;
        auto dur = std::chrono::milliseconds(static_cast<int>(seconds * 1000.0 + 0.5));
        auto it = waitUntil_.find(wait->id);
        auto t = now();
        if (it == waitUntil_.end()) {
            waitUntil_[wait->id] = t + dur;
            return Flow::SkipRest;
        }
        if (t < it->second) return Flow::SkipRest;
        waitUntil_.erase(it);
        return Flow::Next;
    }
    if (auto* ifs = dynamic_cast<const IfStmt*>(&stmt)) {
        bool active = seqActive_[ifs->id];
        if (!active) {
            if (!eval(*ifs->condition, bus).isTruthy()) {
                if (!ifs->elseBody.empty()) return execList(ifs->elseBody, bus, true);
                return Flow::Next;
            }
            seqActive_[ifs->id] = true;
            seqPc_[ifs->id] = 0;
        }
        auto& body = ifs->thenBody;
        size_t pc = seqPc_[ifs->id];
        while (pc < body.size()) {
            seqPc_[ifs->id] = pc;
            const Stmt& child = *body[pc];
            Flow f = exec(child, bus, true);
            if (dynamic_cast<const WaitStmt*>(&child) && f == Flow::SkipRest) {
                return Flow::Next; // wait in progress; keep sequence alive
            }
            if (f == Flow::SkipRest) {
                seqPc_[ifs->id] = pc;
                return Flow::Next;
            }
            ++pc;
            seqPc_[ifs->id] = pc;
        }
        seqActive_[ifs->id] = false;
        seqPc_.erase(ifs->id);
        return Flow::Next;
    }
    if (auto* wh = dynamic_cast<const WhileStmt*>(&stmt)) {
        auto start = std::chrono::steady_clock::now();
        while (eval(*wh->condition, bus).isTruthy()) {
            execList(wh->body, bus, true);
            if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(200)) {
                bus.speech().say("infinite loop");
                break;
            }
        }
        return Flow::Next;
    }
    if (auto* fr = dynamic_cast<const ForStmt*>(&stmt)) {
        auto start = std::chrono::steady_clock::now();
        auto timedOut = [&] {
            if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(200)) {
                bus.speech().say("infinite loop");
                return true;
            }
            return false;
        };
        if (fr->init) exec(*fr->init, bus, true);
        if (fr->variable && fr->from && fr->to) {
            double a = eval(*fr->from, bus).asNumber();
            double b = eval(*fr->to, bus).asNumber();
            double st = fr->step ? eval(*fr->step, bus).asNumber() : 1;
            if (fr->downto) {
                if (st > 0) st = -st;
            }
            if (st == 0) st = fr->downto ? -1 : 1;
            for (double i = a; fr->downto ? i >= b : i <= b; i += st) {
                assign(*fr->variable, Value::number(i), bus, true);
                execList(fr->body, bus, true);
                if (timedOut()) break;
            }
            return Flow::Next;
        }
        while (!fr->condition || eval(*fr->condition, bus).isTruthy()) {
            execList(fr->body, bus, true);
            if (fr->increment) exec(*fr->increment, bus, true);
            if (timedOut()) break;
            if (!fr->condition) break;
        }
        return Flow::Next;
    }
    return Flow::Next;
}

void Vm::tick(DeviceBus& bus) {
    bus_ = &bus;
    // The Engine only loads validated programs; tests may load a recovered
    // program directly to exercise individual statements.
    execList(program_.statements, bus, false);
}

void Vm::collectSaid(const Expr* expr, std::vector<std::string>& out) const {
    if (!expr) return;
    if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
        const builtins::Entry* entry = builtins::find(call->name);
        if (entry && entry->speechPhrase && !call->args.empty()) {
            if (auto* lit = dynamic_cast<const LiteralExpr*>(call->args[0].get())) {
                if (lit->value.kind == ValueKind::String) {
                    std::string phrase = lit->value.s;
                    while (!phrase.empty() && std::isspace(static_cast<unsigned char>(phrase.front())))
                        phrase.erase(phrase.begin());
                    while (!phrase.empty() && std::isspace(static_cast<unsigned char>(phrase.back())))
                        phrase.pop_back();
                    if (!phrase.empty()) out.push_back(phrase);
                }
            }
        }
        for (const auto& a : call->args) collectSaid(a.get(), out);
    } else if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        collectSaid(bin->left.get(), out);
        collectSaid(bin->right.get(), out);
    } else if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        collectSaid(un->inner.get(), out);
    } else if (auto* bet = dynamic_cast<const BetweenExpr*>(expr)) {
        collectSaid(bet->low.get(), out);
        collectSaid(bet->mid.get(), out);
        collectSaid(bet->high.get(), out);
    } else if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        collectSaid(mem->object.get(), out);
    } else if (auto* arr = dynamic_cast<const ArrayExpr*>(expr)) {
        for (const auto& e : arr->elements) collectSaid(e.get(), out);
    }
}

void Vm::collectSaidStmt(const Stmt* stmt, std::vector<std::string>& out) const {
    if (!stmt) return;
    if (auto* as = dynamic_cast<const AssignStmt*>(stmt)) {
        collectSaid(as->target.get(), out);
        collectSaid(as->value.get(), out);
    } else if (auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
        collectSaid(es->expr.get(), out);
    } else if (auto* block = dynamic_cast<const BlockStmt*>(stmt)) {
        for (const auto& s : block->statements) collectSaidStmt(s.get(), out);
    } else if (auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
        collectSaid(ifs->condition.get(), out);
        for (const auto& s : ifs->thenBody) collectSaidStmt(s.get(), out);
        for (const auto& s : ifs->elseBody) collectSaidStmt(s.get(), out);
    } else if (auto* wait = dynamic_cast<const WaitStmt*>(stmt)) {
        collectSaid(wait->duration.get(), out);
    } else if (auto* inc = dynamic_cast<const IncrementStmt*>(stmt)) {
        collectSaid(inc->target.get(), out);
    } else if (auto* wh = dynamic_cast<const WhileStmt*>(stmt)) {
        collectSaid(wh->condition.get(), out);
        for (const auto& s : wh->body) collectSaidStmt(s.get(), out);
    } else if (auto* fr = dynamic_cast<const ForStmt*>(stmt)) {
        collectSaidStmt(fr->init.get(), out);
        collectSaid(fr->condition.get(), out);
        collectSaidStmt(fr->increment.get(), out);
        for (const auto& s : fr->body) collectSaidStmt(s.get(), out);
    }
}

std::vector<std::string> Vm::collectSaidPhrases() const {
    std::vector<std::string> out;
    for (const auto& s : program_.statements) collectSaidStmt(s.get(), out);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

namespace {

double deg2rad(double d) { return d * 3.14159265358979323846 / 180.0; }
double rad2deg(double r) { return r * 180.0 / 3.14159265358979323846; }

}  // namespace

const std::vector<builtins::Entry>& Vm::builtins() {
    static const std::vector<builtins::Entry> table = [] {
        auto fn_said = [](const builtins::Args& args) -> Value {
            int conf = args.size() >= 2 ? static_cast<int>(args.arg(1).asNumber()) : 2;
            return Value::boolean(args.bus.speech().said(args.arg(0).asString(), conf));
        };

        auto fn_keepdown = [](const builtins::Args& args) -> Value {
            bool x = !args.call.args.empty() && args.vm.eval(*args.call.args[0], args.bus).isTruthy();
            double seconds = args.size() >= 2 ? args.arg(1).asNumber() : 0;
            auto t = args.vm.now();
            if (x) {
                args.vm.keepDownUntil_[args.call.id] = t + std::chrono::milliseconds(static_cast<int>(seconds * 1000.0));
                return Value::boolean(true);
            }
            auto it = args.vm.keepDownUntil_.find(args.call.id);
            if (it != args.vm.keepDownUntil_.end() && t < it->second) return Value::boolean(true);
            return Value::boolean(false);
        };

        auto fn_say = [](const builtins::Args& args) -> Value {
            args.bus.speech().say(args.arg(0).asString());
            return Value::boolean(true);
        };

        auto fn_press = [](const builtins::Args& args) -> Value {
            const bool down = args.call.name == "press";
            std::function<void(const Expr&)> apply = [&](const Expr& target) {
                if (auto* bin = dynamic_cast<const BinaryExpr*>(&target);
                    bin && (bin->op == "+" || bin->op == "and")) {
                    apply(*bin->left);
                    apply(*bin->right);
                    return;
                }
                std::string path = args.vm.targetPath(target, args.bus);
                for (char& c : path) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                auto dot = path.find('.');
                std::string root = dot == std::string::npos ? path : path.substr(0, dot);
                std::string rest = dot == std::string::npos ? std::string() : path.substr(dot + 1);
                if (root == "mouse" || root == "fakemouse" || root == "realmouse") {
                    args.bus.mouse().set(rest, Value::boolean(down));
                } else {
                    args.bus.keyboard().setHeld(rest.empty() ? root : rest, down);
                }
            };
            if (!args.call.args.empty()) apply(*args.call.args[0]);
            return Value::boolean(true);
        };

        auto fn_type = [](const builtins::Args& args) -> Value {
            args.bus.keyboard().typeText(args.arg(0).asString());
            return Value::boolean(true);
        };

        auto fn_inc = [](const builtins::Args& args) -> Value {
            if (!args.call.args.empty()) {
                std::string path = args.vm.targetPath(*args.call.args[0], args.bus);
                double n = args.bus.get(path).asNumber() + (args.call.name == "dec" ? -1 : 1);
                args.bus.set(path, Value::number(n), true);
            }
            return Value::boolean(true);
        };

        auto fn_delta = [](const builtins::Args& args) -> Value {
            Value xv = args.arg(0);
            double x = xv.asNumber();
            if (!args.vm.deltaHasPrev_[args.call.id]) {
                args.vm.deltaHasPrev_[args.call.id] = true;
                args.vm.deltaPrev_[args.call.id] = x;
                return Value::number(0, xv.unit);
            }
            double d = x - args.vm.deltaPrev_[args.call.id];
            args.vm.deltaPrev_[args.call.id] = x;
            return Value::number(d, xv.unit);
        };

        auto fn_smooth = [](const builtins::Args& args) -> Value {
            Value xv = args.arg(0);
            double x = xv.asNumber();
            int extra = args.size() >= 2 ? std::max(1, static_cast<int>(args.arg(1).asNumber())) : 5;
            auto& hist = args.vm.smoothHist_[args.call.id];
            hist.push_back(x);
            while (static_cast<int>(hist.size()) > extra + 1) hist.erase(hist.begin());
            double sum = 0;
            for (double v : hist) sum += v;
            return Value::number(sum / static_cast<double>(hist.size()), xv.unit);
        };

        auto fn_pressed = [](const builtins::Args& args) -> Value {
            bool cur = !args.call.args.empty() && args.vm.eval(*args.call.args[0], args.bus).isTruthy();
            bool prev = args.vm.edgePrev_[args.call.id];
            args.vm.edgePrev_[args.call.id] = cur;
            return Value::boolean(cur && !prev);
        };

        auto fn_released = [](const builtins::Args& args) -> Value {
            bool cur = !args.call.args.empty() && args.vm.eval(*args.call.args[0], args.bus).isTruthy();
            bool prev = args.vm.edgePrev_[args.call.id];
            args.vm.edgePrev_[args.call.id] = cur;
            return Value::boolean(!cur && prev);
        };

        auto fn_screenpixel = [](const builtins::Args& args) -> Value {
            int x = static_cast<int>(args.arg(0).asNumber());
            int y = static_cast<int>(args.arg(1).asNumber());
            HDC dc = GetDC(nullptr);
            COLORREF c = dc ? GetPixel(dc, x, y) : 0;
            if (dc) ReleaseDC(nullptr, dc);
            int rgb = (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
            return Value::number(rgb);
        };

        auto fn_inttohex = [](const builtins::Args& args) -> Value {
            long long n = static_cast<long long>(args.arg(0).asNumber());
            int digits = args.size() >= 2 ? static_cast<int>(args.arg(1).asNumber()) : 0;
            char buf[32];
            if (digits > 0) std::snprintf(buf, sizeof(buf), "%0*llX", digits, n);
            else std::snprintf(buf, sizeof(buf), "%llX", n);
            return Value::string(buf);
        };

        auto fn_kalman = [](const builtins::Args& args) -> Value {
            return args.arg(0);
        };

        auto fn_removeunits = [](const builtins::Args& args) -> Value {
            Value v = args.arg(0);
            v.unit.clear();
            return v;
        };

        auto fn_roundto = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber();
            double digits = args.size() >= 2 ? args.arg(1).asNumber() : -2;
            double scale = std::pow(10.0, -digits);
            return Value::number(std::round(x / scale) * scale, args.arg(0).unit);
        };

        auto fn_doubleclicked = [](const builtins::Args& args) -> Value {
            bool cur = !args.call.args.empty() && args.vm.eval(*args.call.args[0], args.bus).isTruthy();
            bool prev = args.vm.edgePrev_[args.call.id];
            args.vm.edgePrev_[args.call.id] = cur;
            if (cur && !prev) {
                auto t = args.vm.now();
                auto it = args.vm.lastClickAt_.find(args.call.id);
                double window = args.bus.mouse().get("doubleclicktime").asNumber();
                if (window <= 0) window = 0.5;
                if (it != args.vm.lastClickAt_.end() && t - it->second < std::chrono::milliseconds(static_cast<int>(window * 1000))) {
                    args.vm.lastClickAt_.erase(it);
                    return Value::boolean(true);
                }
                args.vm.lastClickAt_[args.call.id] = t;
            }
            return Value::boolean(false);
        };

        auto fn_helddown = [](const builtins::Args& args) -> Value {
            bool x = !args.call.args.empty() && args.vm.eval(*args.call.args[0], args.bus).isTruthy();
            double seconds = args.size() >= 2 ? args.arg(1).asNumber() : 0;
            auto t = args.vm.now();
            if (!x) {
                args.vm.heldSince_.erase(args.call.id);
                return Value::boolean(false);
            }
            if (!args.vm.heldSince_.count(args.call.id)) args.vm.heldSince_[args.call.id] = t;
            return Value::boolean(t - args.vm.heldSince_[args.call.id] >= std::chrono::milliseconds(static_cast<int>(seconds * 1000)));
        };

        auto fn_swallow = [](const builtins::Args& args) -> Value {
            std::string path = args.call.args.empty() ? std::string() : args.vm.targetPath(*args.call.args[0], args.bus);
            for (char& c : path) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            auto dot = path.find('.');
            std::string key = dot == std::string::npos ? path : path.substr(dot + 1);
            args.bus.keyboard().swallow(key, true);
            return args.bus.keyboard().get(key);
        };

        auto fn_maprange = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber(), a = args.arg(1).asNumber(), b = args.arg(2).asNumber(), c = args.arg(3).asNumber(),
                   d = args.arg(4).asNumber();
            if (b == a) return Value::number(c, args.arg(0).unit);
            return Value::number(c + (x - a) * (d - c) / (b - a), args.arg(0).unit);
        };

        auto fn_ensuremaprange = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber(), a = args.arg(1).asNumber(), b = args.arg(2).asNumber(), c = args.arg(3).asNumber(),
                   d = args.arg(4).asNumber();
            if (b == a) return Value::number(c, args.arg(0).unit);
            double t = (x - a) / (b - a);
            t = std::clamp(t, 0.0, 1.0);
            return Value::number(c + t * (d - c), args.arg(0).unit);
        };

        auto fn_ensurerange = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber(), a = args.arg(1).asNumber(), b = args.arg(2).asNumber();
            if (a > b) std::swap(a, b);
            return Value::number(std::clamp(x, a, b), args.arg(0).unit);
        };

        auto fn_inrange = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber(), a = args.arg(1).asNumber(), b = args.arg(2).asNumber();
            if (a > b) std::swap(a, b);
            return Value::boolean(x >= a && x <= b);
        };

        auto fn_deadzone = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber();
            double a = args.size() >= 2 ? args.arg(1).asNumber() : 0.1;
            if (std::fabs(x) <= a) return Value::number(0, args.arg(0).unit);
            double s = x < 0 ? -1 : 1;
            return Value::number(s * (std::fabs(x) - a) / (1.0 - a), args.arg(0).unit);
        };

        auto fn_abs = [](const builtins::Args& args) -> Value {
            Value xv = args.arg(0);
            if (xv.kind == ValueKind::Vector) {
                double s = 0;
                for (double v : xv.vec) s += v * v;
                return Value::number(std::sqrt(s), xv.unit);
            }
            return Value::number(std::fabs(xv.asNumber()), xv.unit);
        };

        auto fn_min = [](const builtins::Args& args) -> Value {
            return Value::number(std::min(args.arg(0).asNumber(), args.arg(1).asNumber()), args.arg(0).unit);
        };

        auto fn_max = [](const builtins::Args& args) -> Value {
            return Value::number(std::max(args.arg(0).asNumber(), args.arg(1).asNumber()), args.arg(0).unit);
        };

        auto fn_sign = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber();
            return Value::number(x < 0 ? -1 : x > 0 ? 1 : 0);
        };

        auto fn_sqrt = [](const builtins::Args& args) -> Value {
            return Value::number(std::sqrt(std::max(0.0, args.arg(0).asNumber())), args.arg(0).unit);
        };

        auto fn_sqr = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber();
            return Value::number(x * x, args.arg(0).unit);
        };

        auto fn_power = [](const builtins::Args& args) -> Value {
            return Value::number(std::pow(args.arg(0).asNumber(), args.arg(1).asNumber()));
        };

        auto fn_sin = [](const builtins::Args& args) -> Value {
            return Value::number(std::sin(deg2rad(args.arg(0).asNumber())));
        };

        auto fn_cos = [](const builtins::Args& args) -> Value {
            return Value::number(std::cos(deg2rad(args.arg(0).asNumber())));
        };

        auto fn_tan = [](const builtins::Args& args) -> Value {
            return Value::number(std::tan(deg2rad(args.arg(0).asNumber())));
        };

        auto fn_asin = [](const builtins::Args& args) -> Value {
            return Value::number(rad2deg(std::asin(std::clamp(args.arg(0).asNumber(), -1.0, 1.0))));
        };

        auto fn_acos = [](const builtins::Args& args) -> Value {
            return Value::number(rad2deg(std::acos(std::clamp(args.arg(0).asNumber(), -1.0, 1.0))));
        };

        auto fn_atan = [](const builtins::Args& args) -> Value {
            return Value::number(rad2deg(std::atan(args.arg(0).asNumber())));
        };

        auto fn_atan2 = [](const builtins::Args& args) -> Value {
            return Value::number(rad2deg(std::atan2(args.arg(0).asNumber(), args.arg(1).asNumber())));
        };

        auto fn_sinh = [](const builtins::Args& args) -> Value {
            return Value::number(std::sinh(deg2rad(args.arg(0).asNumber())));
        };

        auto fn_cosh = [](const builtins::Args& args) -> Value {
            return Value::number(std::cosh(deg2rad(args.arg(0).asNumber())));
        };

        auto fn_tanh = [](const builtins::Args& args) -> Value {
            return Value::number(std::tanh(deg2rad(args.arg(0).asNumber())));
        };

        auto fn_exp = [](const builtins::Args& args) -> Value {
            return Value::number(std::exp(args.arg(0).asNumber()), args.arg(0).unit);
        };

        auto fn_ln = [](const builtins::Args& args) -> Value {
            return Value::number(std::log(std::max(1e-300, args.arg(0).asNumber())));
        };

        auto fn_log10 = [](const builtins::Args& args) -> Value {
            return Value::number(std::log10(std::max(1e-300, args.arg(0).asNumber())));
        };

        auto fn_log2 = [](const builtins::Args& args) -> Value {
            return Value::number(std::log2(std::max(1e-300, args.arg(0).asNumber())));
        };

        auto fn_logn = [](const builtins::Args& args) -> Value {
            return Value::number(std::log(std::max(1e-300, args.arg(1).asNumber())) /
                                 std::log(std::max(1e-300, args.arg(0).asNumber())));
        };

        auto fn_iszero = [](const builtins::Args& args) -> Value {
            return Value::boolean(args.arg(0).asNumber() == 0);
        };

        auto fn_isnan = [](const builtins::Args& args) -> Value {
            return Value::boolean(std::isnan(args.arg(0).asNumber()));
        };

        auto fn_isinfinite = [](const builtins::Args& args) -> Value {
            return Value::boolean(std::isinf(args.arg(0).asNumber()));
        };

        auto fn_odd = [](const builtins::Args& args) -> Value {
            return Value::boolean((static_cast<long long>(args.arg(0).asNumber()) & 1) != 0);
        };

        auto fn_pred = [](const builtins::Args& args) -> Value {
            return Value::number(args.arg(0).asNumber() - 1, args.arg(0).unit);
        };

        auto fn_succ = [](const builtins::Args& args) -> Value {
            return Value::number(args.arg(0).asNumber() + 1, args.arg(0).unit);
        };

        auto fn_timestamp = [](const builtins::Args& args) -> Value {
            auto t = args.vm.now().time_since_epoch();
            return Value::number(std::chrono::duration<double>(t).count(), "s");
        };

        auto fn_now = [](const builtins::Args& args) -> Value {
            auto t = std::chrono::system_clock::now();
            double ole = std::chrono::duration<double>(t.time_since_epoch()).count() / 86400.0 + 25569.0;
            if (args.call.name == "time") ole = ole - std::floor(ole);
            if (args.call.name == "date") ole = std::floor(ole);
            return Value::number(ole, "d");
        };

        auto fn_samevalue = [](const builtins::Args& args) -> Value {
            double eps = args.size() >= 3 ? args.arg(2).asNumber() : args.bus.get("pie.epsilon").asNumber();
            if (eps <= 0) eps = 1e-4;
            return Value::boolean(std::fabs(args.arg(0).asNumber() - args.arg(1).asNumber()) <= eps);
        };

        auto fn_inset = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber();
            for (size_t i = 1; i < args.size(); ++i)
                if (args.arg(i).asNumber() == x) return Value::boolean(true);
            return Value::boolean(false);
        };

        auto fn_floor = [](const builtins::Args& args) -> Value {
            return Value::number(std::floor(args.arg(0).asNumber()), args.arg(0).unit);
        };

        auto fn_ceil = [](const builtins::Args& args) -> Value {
            return Value::number(std::ceil(args.arg(0).asNumber()), args.arg(0).unit);
        };

        auto fn_round = [](const builtins::Args& args) -> Value {
            return Value::number(std::round(args.arg(0).asNumber()), args.arg(0).unit);
        };

        auto fn_trunc = [](const builtins::Args& args) -> Value {
            return Value::number(std::trunc(args.arg(0).asNumber()), args.arg(0).unit);
        };

        auto fn_frac = [](const builtins::Args& args) -> Value {
            double x = args.arg(0).asNumber();
            return Value::number(x - std::trunc(x), args.arg(0).unit);
        };

        auto fn_random = [](const builtins::Args& args) -> Value {
            static std::mt19937 rng{std::random_device{}()};
            if (args.call.args.empty()) {
                std::uniform_real_distribution<double> dist(0.0, 1.0);
                return Value::number(dist(rng));
            }
            int n = std::max(1, static_cast<int>(args.arg(0).asNumber()));
            std::uniform_int_distribution<int> dist(0, n - 1);
            return Value::number(dist(rng));
        };

        auto fn_randomrange = [](const builtins::Args& args) -> Value {
            static std::mt19937 rng{std::random_device{}()};
            int a = static_cast<int>(args.arg(0).asNumber());
            int b = static_cast<int>(args.arg(1).asNumber());
            if (a > b) std::swap(a, b);
            std::uniform_int_distribution<int> dist(a, b);
            return Value::number(dist(rng));
        };

        auto fn_beep = [](const builtins::Args& args) -> Value {
            if (args.size() >= 2)
                Beep(static_cast<DWORD>(args.arg(0).asNumber()), static_cast<DWORD>(args.arg(1).asNumber() * 1000));
            else
                MessageBeep(MB_OK);
            return Value::boolean(true);
        };

        auto fn_execute = [](const builtins::Args& args) -> Value {
            std::string cmd = args.arg(0).asString();
            std::wstring w(cmd.begin(), cmd.end());
            ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return Value::boolean(true);
        };

        auto fn_debugprint = [](const builtins::Args& args) -> Value {
            args.bus.set("debug", args.arg(0), true);
            return Value::boolean(true);
        };

        auto fn_controlpanelspeech = [](const builtins::Args& args) -> Value {
            ShellExecuteW(nullptr, L"open", L"control.exe", L"/name Microsoft.SpeechRecognition", nullptr, SW_SHOWNORMAL);
            return Value::boolean(true);
        };

        auto fn_controlpanelkeyboard = [](const builtins::Args& args) -> Value {
            ShellExecuteW(nullptr, L"open", L"control.exe", L"keyboard", nullptr, SW_SHOWNORMAL);
            return Value::boolean(true);
        };

        auto fn_controlpanelmouse = [](const builtins::Args& args) -> Value {
            ShellExecuteW(nullptr, L"open", L"control.exe", L"mouse", nullptr, SW_SHOWNORMAL);
            return Value::boolean(true);
        };

        auto fn_controlpanelmidi = [](const builtins::Args& args) -> Value {
            ShellExecuteW(nullptr, L"open", L"control.exe", L"mmsys.cpl", nullptr, SW_SHOWNORMAL);
            return Value::boolean(true);
        };

        auto fn_playsound = [](const builtins::Args& args) -> Value {
            std::string f = args.arg(0).asString();
            std::wstring w(f.begin(), f.end());
            PlaySoundW(w.c_str(), nullptr, SND_FILENAME | SND_ASYNC);
            return Value::boolean(true);
        };

        auto fn_hidepie = [](const builtins::Args& args) -> Value {
            args.bus.hideRequested = true;
            return Value::boolean(true);
        };

        auto fn_showpie = [](const builtins::Args& args) -> Value {
            args.bus.showRequested = true;
            return Value::boolean(true);
        };

        auto fn_exitpie = [](const builtins::Args& args) -> Value {
            args.bus.exitRequested = true;
            return Value::boolean(true);
        };

        auto fn_sendosc = [](const builtins::Args& args) -> Value {
            const bool bc = args.call.name == "broadcastosc";
            std::string ip = bc ? std::string("broadcast") : args.arg(0).asString();
            int port = static_cast<int>(args.arg(bc ? 0 : 1).asNumber());
            std::string addr = args.arg(bc ? 1 : 2).asString();
            std::vector<Value> params;
            for (size_t i = bc ? 2 : 3; i < args.size(); ++i) params.push_back(args.arg(i));
            args.bus.sendOsc(ip, port, addr, params);
            return Value::boolean(true);
        };

        auto fn_wiimotepoke = [](const builtins::Args& args) -> Value {
            int idx = args.size() >= 3 ? static_cast<int>(args.arg(0).asNumber()) : 1;
            int addr = static_cast<int>(args.arg(args.size() >= 3 ? 1 : 0).asNumber());
            int val = static_cast<int>(args.arg(args.size() >= 3 ? 2 : 1).asNumber());
            args.bus.controllers().pokeWiimote(idx, addr, val);
            return Value::boolean(true);
        };

        auto fn_wiimotesend = [](const builtins::Args& args) -> Value {
            int idx = static_cast<int>(args.arg(0).asNumber());
            int report = static_cast<int>(args.arg(1).asNumber());
            std::vector<int> bytes;
            for (size_t i = 2; i < args.size(); ++i) bytes.push_back(static_cast<int>(args.arg(i).asNumber()));
            args.bus.controllers().sendWiimote(idx, report, bytes);
            return Value::boolean(true);
        };

        auto fn_beephand = [](const builtins::Args& args) -> Value {
            if (!args.bus.dryRun) MessageBeep(MB_ICONHAND);
            return Value::boolean(true);
        };

        auto fn_beepquestion = [](const builtins::Args& args) -> Value {
            if (!args.bus.dryRun) MessageBeep(MB_ICONQUESTION);
            return Value::boolean(true);
        };

        auto fn_beepdefault = [](const builtins::Args& args) -> Value {
            if (!args.bus.dryRun) MessageBeep(MB_OK);
            return Value::boolean(true);
        };

        auto fn_controlpanel = [](const builtins::Args& args) -> Value {
            if (!args.bus.dryRun) ShellExecuteW(nullptr, L"open", L"control.exe", nullptr, nullptr, SW_SHOWNORMAL);
            return Value::boolean(true);
        };

        auto fn_flashpiewindow = [](const builtins::Args& args) -> Value {
            args.bus.flashRequested = true;
            return Value::boolean(true);
        };

        auto fn_minimizepie = [](const builtins::Args& args) -> Value {
            args.bus.minimizeRequested = true;
            return Value::boolean(true);
        };

        auto fn_maximizepie = [](const builtins::Args& args) -> Value {
            args.bus.maximizeRequested = true;
            return Value::boolean(true);
        };

        auto fn_restorepie = [](const builtins::Args& args) -> Value {
            args.bus.restoreRequested = true;
            return Value::boolean(true);
        };

        auto fn_addcode = [](const builtins::Args&) -> Value { return Value::boolean(true); };

        auto fn_beepasterisk = [](const builtins::Args& args) -> Value {
            MessageBeep(MB_ICONASTERISK);
            return Value::boolean(true);
        };

        auto fn_beepexclamation = [](const builtins::Args& args) -> Value {
            MessageBeep(MB_ICONEXCLAMATION);
            return Value::boolean(true);
        };

        auto fn_controlpanelppjoy = [](const builtins::Args& args) -> Value {
            ShellExecuteW(nullptr, L"open", L"control.exe", L"ppjoy.cpl", nullptr, SW_SHOWNORMAL);
            return Value::boolean(true);
        };

        return std::vector<builtins::Entry>{
            {"said", "Said", fn_said, -1, false, true},
            {"keepdown", "KeepDown", fn_keepdown},
            {"askedfor", "AskedFor", fn_said, -1, false, true},
            {"say", "Say", fn_say, 1},
            {"press", "Press", fn_press, 1},
            {"release", "Release", fn_press, 1},
            {"type", "Type", fn_type, 1},
            {"inc", "Inc", fn_inc},
            {"dec", "Dec", fn_inc},
            {"delta", "Delta", fn_delta},
            {"smooth", "Smooth", fn_smooth},
            {"pressed", "Pressed", fn_pressed},
            {"clicked", "Clicked", fn_pressed},
            {"singleclicked", "SingleClicked", fn_pressed},
            {"released", "Released", fn_released},
            {"screenpixel", "ScreenPixel", fn_screenpixel},
            {"inttohex", "IntToHex", fn_inttohex},
            {"kalman", "Kalman", fn_kalman},
            {"removeunits", "RemoveUnits", fn_removeunits},
            {"roundto", "RoundTo", fn_roundto},
            {"simpleroundto", "SimpleRoundTo", fn_roundto},
            {"doubleclicked", "DoubleClicked", fn_doubleclicked},
            {"helddown", "HeldDown", fn_helddown},
            {"swallow", "Swallow", fn_swallow, 1},
            {"maprange", "MapRange", fn_maprange},
            {"ensuremaprange", "EnsureMapRange", fn_ensuremaprange},
            {"ensurerange", "EnsureRange", fn_ensurerange},
            {"inrange", "InRange", fn_inrange},
            {"deadzone", "Deadzone", fn_deadzone},
            {"abs", "Abs", fn_abs},
            {"min", "Min", fn_min},
            {"max", "Max", fn_max},
            {"sign", "Sign", fn_sign},
            {"sqrt", "Sqrt", fn_sqrt},
            {"sqr", "Sqr", fn_sqr},
            {"power", "Power", fn_power},
            {"intpower", "IntPower", fn_power},
            {"sin", "Sin", fn_sin},
            {"cos", "Cos", fn_cos},
            {"tan", "Tan", fn_tan},
            {"asin", "ASin", fn_asin},
            {"acos", "ACos", fn_acos},
            {"atan", "ATan", fn_atan},
            {"atan2", "ATan2", fn_atan2},
            {"arctan2", "ArcTan2", fn_atan2},
            {"sinh", "Sinh", fn_sinh},
            {"cosh", "Cosh", fn_cosh},
            {"tanh", "Tanh", fn_tanh},
            {"arcsin", "ArcSin", fn_asin},
            {"exp", "Exp", fn_exp},
            {"ln", "Ln", fn_ln},
            {"log10", "Log10", fn_log10},
            {"log2", "Log2", fn_log2},
            {"logn", "LogN", fn_logn},
            {"iszero", "IsZero", fn_iszero},
            {"isnan", "IsNaN", fn_isnan},
            {"isinfinite", "IsInfinite", fn_isinfinite},
            {"odd", "Odd", fn_odd},
            {"pred", "Pred", fn_pred},
            {"succ", "Succ", fn_succ},
            {"timestamp", "TimeStamp", fn_timestamp, 0},
            {"gettimestamp", "GetTimeStamp", fn_timestamp, 0},
            {"now", "Now", fn_now, 0},
            {"date", "Date", fn_now, 0},
            {"time", "Time", fn_now, 0},
            {"samevalue", "SameValue", fn_samevalue},
            {"inset", "InSet", fn_inset},
            {"floor", "Floor", fn_floor},
            {"ceil", "Ceil", fn_ceil},
            {"round", "Round", fn_round},
            {"trunc", "Trunc", fn_trunc},
            {"int", "Int", fn_trunc},
            {"frac", "Frac", fn_frac},
            {"random", "Random", fn_random, 0},
            {"randomrange", "RandomRange", fn_randomrange},
            {"beep", "Beep", fn_beep, 1},
            {"execute", "Execute", fn_execute, 1},
            {"chain", "Chain", fn_execute, 1},
            {"debugprint", "DebugPrint", fn_debugprint, 1},
            {"display", "Display", fn_debugprint, 1},
            {"controlpanelspeech", "ControlPanelSpeech", fn_controlpanelspeech, 0},
            {"controlpanelkeyboard", "ControlPanelKeyboard", fn_controlpanelkeyboard, 0},
            {"controlpanelmouse", "ControlPanelMouse", fn_controlpanelmouse, 0},
            {"controlpanelmidi", "ControlPanelMidi", fn_controlpanelmidi, 0},
            {"typeunicode", "TypeUnicode", fn_type, 1},
            {"playsound", "PlaySound", fn_playsound, 1},
            {"hidepie", "HidePie", fn_hidepie, 0},
            {"showpie", "ShowPie", fn_showpie, 0},
            {"exitpie", "ExitPie", fn_exitpie, 0},
            {"exitprogram", "ExitProgram", fn_exitpie, 0},
            {"sendosc", "SendOsc", fn_sendosc, 1},
            {"broadcastosc", "BroadcastOsc", fn_sendosc, 1},
            {"wiimotepoke", "WiimotePoke", fn_wiimotepoke, 1},
            {"wiimotesend", "WiimoteSend", fn_wiimotesend, 1},
            {"beephand", "BeepHand", fn_beephand, 0},
            {"beepquestion", "BeepQuestion", fn_beepquestion, 0},
            {"beepdefault", "BeepDefault", fn_beepdefault, 0},
            {"controlpanel", "ControlPanel", fn_controlpanel, 0},
            {"controlpaneljoystick", "ControlPanelJoystick", fn_controlpanel, 0},
            {"flashpiewindow", "FlashPieWindow", fn_flashpiewindow, 0},
            {"minimizepie", "MinimizePie", fn_minimizepie, 0},
            {"maximizepie", "MaximizePie", fn_maximizepie, 0},
            {"restorepie", "RestorePie", fn_restorepie, 0},
            {"unminimizepie", "UnMinimizePie", fn_restorepie, 0},
            {"unmaximizepie", "UnMaximizePie", fn_restorepie, 0},
            {"addcode", "AddCode", fn_addcode, 0},
            {"beepasterisk", "BeepAsterisk", fn_beepasterisk, 0},
            {"beepexclamation", "BeepExclamation", fn_beepexclamation, 0},
            {"controlpanelppjoy", "ControlPanelPPJoy", fn_controlpanelppjoy, 0},
            {"toggle", "Toggle", {}, -1, true},
        };
    }();
    return table;
}

namespace builtins {

const std::vector<Entry>& entries() { return Vm::builtins(); }

Value Args::arg(size_t i) const {
    if (i >= call.args.size()) return Value::null();
    return vm.eval(*call.args[i], bus);
}

const Entry* find(std::string_view name) {
    static const std::unordered_map<std::string_view, const Entry*> index = [] {
        std::unordered_map<std::string_view, const Entry*> map;
        for (const auto& entry : entries()) map.emplace(entry.name, &entry);
        return map;
    }();
    auto it = index.find(name);
    return it == index.end() ? nullptr : it->second;
}

const std::vector<std::string>& hintNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        for (const auto& entry : entries()) {
            out.push_back(entry.display);
        }
        return out;
    }();
    return names;
}

}  // namespace builtins
