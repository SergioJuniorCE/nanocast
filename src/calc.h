// The arithmetic core of Tinycast's calculator: CalcTokenizer, CalcExpressionParser, CalcMath and CalcFormatter,
// cut to plain numbers. AGPL-3.0, as Tinycast. Pure: no UI, no I/O.
// shortcut: no units, currency, dates, time zones, number bases, bitwise or comparison operators, and English
// number format only ("1,5" is not 1.5); port the matching Features/Calculator/Model file when one is wanted.
#pragma once
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace calc {

struct Result {
    std::wstring display;  // grouped: "1,234.5"
    std::wstring copy;     // what lands on the clipboard: "1234.5"
};

namespace detail {

struct Token {
    enum Kind { Number, Ident, Op } kind;
    double number = 0;
    std::wstring ident;
    wchar_t op = 0;  // + - * / ^ ( ) ! % , and 'm' for a remainder
};

inline bool letter(wchar_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == 0x3C0 || c == 0x3C4; }
inline bool digit(wchar_t c) { return c >= '0' && c <= '9'; }
inline bool blank(wchar_t c) {
    return c == ' ' || (c >= 9 && c <= 13) || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F ||
           c == 0x205F || c == 0x3000;
}

// nil on any character that can't be calculator input: "not a calculation", not an error.
inline std::optional<std::vector<Token>> tokenize(const std::wstring& s) {
    std::vector<Token> tokens;
    auto endsOperand = [&] {
        if (tokens.empty()) return false;
        const Token& t = tokens.back();
        return t.kind == Token::Number || (t.kind == Token::Op && (t.op == ')' || t.op == '!' || t.op == '%'));
    };
    size_t i = 0, n = s.size();
    int depth = 0;
    while (i < n) {
        wchar_t c = s[i];
        if (blank(c)) { ++i; continue; }
        if (digit(c) || (c == '.' && i + 1 < n && digit(s[i + 1]))) {
            std::wstring text;
            while (i < n) {
                if (digit(s[i]) || s[i] == '.') text += s[i++];
                // `1,000` groups thousands, but only outside parentheses, where a comma separates arguments.
                else if (s[i] == ',' && depth == 0 && i + 3 < n && digit(s[i + 1]) && digit(s[i + 2]) &&
                         digit(s[i + 3]) && (i + 4 >= n || !digit(s[i + 4])) && text.find('.') == std::wstring::npos)
                    ++i;
                else break;
            }
            // Only while the exponent hugs the mantissa: a spaced `2 e` stays 2 × e.
            if (i + 1 < n && (s[i] == 'e' || s[i] == 'E')) {
                size_t j = i + 1;
                if (s[j] == '+' || s[j] == '-') ++j;
                if (j < n && digit(s[j])) {
                    size_t mark = i;
                    i = j;
                    while (i < n && digit(s[i])) ++i;
                    text += s.substr(mark, i - mark);
                }
            }
            if (std::count(text.begin(), text.end(), L'.') > 1) return std::nullopt;
            tokens.push_back({Token::Number, wcstod(text.c_str(), nullptr)});
            continue;
        }
        if (letter(c)) {
            size_t start = i;
            while (i < n && letter(s[i])) ++i;
            std::wstring word = s.substr(start, i - start);
            if (i < n && s[i] == '2' && (word == L"log" || word == L"atan")) word += s[i++];  // log2, atan2
            for (auto& ch : word) ch = (wchar_t)towlower(ch);
            // `2x3` and `2 x 3` multiply: an x between two operands.
            if (word == L"x" && endsOperand()) {
                size_t j = i;
                while (j < n && blank(s[j])) ++j;
                if (j < n && (digit(s[j]) || s[j] == '.' || s[j] == '(')) {
                    tokens.push_back({Token::Op, 0, {}, '*'});
                    continue;
                }
            }
            if (word == L"plus") tokens.push_back({Token::Op, 0, {}, '+'});
            else if (word == L"minus") tokens.push_back({Token::Op, 0, {}, '-'});
            else if (word == L"times") tokens.push_back({Token::Op, 0, {}, '*'});
            else if (word == L"mod") tokens.push_back({Token::Op, 0, {}, 'm'});
            else if (word == L"percent") tokens.push_back({Token::Op, 0, {}, '%'});
            else if (word == L"squared" || word == L"cubed") {
                tokens.push_back({Token::Op, 0, {}, '^'});
                tokens.push_back({Token::Number, word == L"squared" ? 2.0 : 3.0});
            } else tokens.push_back({Token::Ident, 0, word});
            continue;
        }
        wchar_t op = 0;
        switch (c) {
        case '+': case '!': case '^': case ',': case '-': case '/': op = c; break;
        case '(': op = c, ++depth; break;
        case ')': op = c, --depth; break;
        case '*':
            if (i + 1 < n && s[i + 1] == '*') op = '^', ++i;  // 2**3
            else op = '*';
            break;
        case 0xD7: op = '*'; break;  // ×
        case 0xF7: op = '/'; break;  // ÷
        case 0x2212: op = '-'; break;  // −
        case '%':
            // A percent hugs its number, so only `12 % 5` is a remainder; `12% 5` stays a percent.
            op = i > 0 && blank(s[i - 1]) && i + 1 < n && blank(s[i + 1]) && endsOperand() ? 'm' : '%';
            break;
        default: return std::nullopt;
        }
        tokens.push_back({Token::Op, 0, {}, op});
        ++i;
    }
    return tokens;
}

inline double constant(const std::wstring& name) {
    if (name == L"pi" || name == L"\x3C0") return std::numbers::pi;
    if (name == L"e") return std::numbers::e;
    if (name == L"tau" || name == L"\x3C4") return 2 * std::numbers::pi;
    if (name == L"phi") return std::numbers::phi;
    if (name == L"half") return 0.5;
    return NAN;
}

// CalcMath.functions: one argument, applied to the operand that follows ("sqrt 16", "sqrt(16)").
inline bool unary(const std::wstring& name, double x, double& out) {
    static const struct { const wchar_t* name; double (*f)(double); } table[] = {
        {L"sqrt", [](double v) { return std::sqrt(v); }},   {L"log", [](double v) { return std::log10(v); }},
        {L"ln", [](double v) { return std::log(v); }},      {L"sin", [](double v) { return std::sin(v); }},
        {L"cos", [](double v) { return std::cos(v); }},     {L"tan", [](double v) { return std::tan(v); }},
        {L"abs", [](double v) { return std::fabs(v); }},    {L"floor", [](double v) { return std::floor(v); }},
        {L"ceil", [](double v) { return std::ceil(v); }},   {L"round", [](double v) { return std::round(v); }},
        {L"cot", [](double v) { return 1 / std::tan(v); }}, {L"sec", [](double v) { return 1 / std::cos(v); }},
        {L"csc", [](double v) { return 1 / std::sin(v); }}, {L"asin", [](double v) { return std::asin(v); }},
        {L"acos", [](double v) { return std::acos(v); }},   {L"atan", [](double v) { return std::atan(v); }},
        {L"arcsin", [](double v) { return std::asin(v); }}, {L"arccos", [](double v) { return std::acos(v); }},
        {L"arctan", [](double v) { return std::atan(v); }}, {L"sinh", [](double v) { return std::sinh(v); }},
        {L"cosh", [](double v) { return std::cosh(v); }},   {L"tanh", [](double v) { return std::tanh(v); }},
        {L"asinh", [](double v) { return std::asinh(v); }}, {L"acosh", [](double v) { return std::acosh(v); }},
        {L"atanh", [](double v) { return std::atanh(v); }}, {L"cbrt", [](double v) { return std::cbrt(v); }},
        {L"exp", [](double v) { return std::exp(v); }},     {L"log2", [](double v) { return std::log2(v); }},
        {L"sign", [](double v) { return v > 0 ? 1.0 : (v < 0 ? -1.0 : 0.0); }},
        {L"trunc", [](double v) { return std::trunc(v); }},
    };
    for (auto& f : table)
        if (name == f.name) return out = f.f(x), true;
    return false;
}

inline bool isUnary(const std::wstring& name) {
    double ignored;
    return unary(name, 0, ignored);
}

inline bool isMulti(const std::wstring& name) {
    for (auto n : {L"hypot", L"round", L"log", L"gcd", L"lcm", L"atan2", L"pow", L"root", L"fmod", L"min", L"max",
                   L"sum", L"avg", L"mean", L"average", L"median", L"count", L"stddev", L"stdev"})
        if (name == n) return true;
    return false;
}

constexpr double kMaxExact = 9007199254740992.0;  // 2^53: every integer below is exact in a double

// CalcMath.evaluate: functions written with parentheses and commas.
inline std::optional<double> evaluate(const std::wstring& name, std::vector<double> v) {
    if (v.empty()) return std::nullopt;
    for (double x : v)
        if (!std::isfinite(x)) return std::nullopt;
    double r, first = v[0], count = (double)v.size();
    auto mean = [&] { double m = 0; for (double x : v) m += x / count; return m; };
    if (name == L"min") r = *std::min_element(v.begin(), v.end());
    else if (name == L"max") r = *std::max_element(v.begin(), v.end());
    else if (name == L"sum") { r = 0; for (double x : v) r += x; }
    else if (name == L"avg" || name == L"mean" || name == L"average") r = mean();
    else if (name == L"median") {
        std::sort(v.begin(), v.end());
        size_t mid = v.size() / 2;
        r = v.size() % 2 ? v[mid] : (v[mid - 1] + v[mid]) / 2;
    } else if (name == L"count") r = count;
    else if (name == L"stddev" || name == L"stdev") {
        // The sample deviation, as spreadsheets' STDEV: a typed list is a sample, not a population.
        if (v.size() < 2) return std::nullopt;
        double m = mean(), squares = 0;
        for (double x : v) squares += (x - m) * (x - m);
        r = std::sqrt(squares / (count - 1));
    } else if (name == L"hypot") { r = 0; for (double x : v) r = std::hypot(r, x); }
    else if (name == L"gcd" || name == L"lcm") {
        long long acc = name == L"gcd" ? 0 : 1;
        for (double x : v) {
            if (std::fabs(x) >= kMaxExact || x != std::trunc(x)) return std::nullopt;
            long long positive = std::llabs((long long)x), a = acc, b = positive;
            while (b) { long long t = a % b; a = b; b = t; }
            if (name == L"gcd") acc = a;
            else if (a == 0) acc = 0;
            else {
                long long step = acc / a;
                if (positive && step > LLONG_MAX / positive) return std::nullopt;
                acc = step * positive;
            }
        }
        if ((double)std::llabs(acc) >= kMaxExact) return std::nullopt;
        return (double)acc;
    } else if (v.size() == 1 && unary(name, first, r)) {
    } else if (v.size() == 2) {
        double second = v[1];
        if (name == L"round") {
            if (second != std::trunc(second) || std::fabs(second) > 308) return std::nullopt;
            double factor = std::pow(10, second), scaled = first * factor;
            r = std::isfinite(scaled) ? std::round(scaled) / factor : first;
        } else if (name == L"log") {
            if (first <= 0 || second <= 0 || second == 1) return std::nullopt;
            r = std::log(first) / std::log(second);
        } else if (name == L"atan2") r = std::atan2(first, second);
        else if (name == L"pow") r = std::pow(first, second);
        else if (name == L"root") {
            if (second == 0) return std::nullopt;
            bool oddInteger = second == std::round(second) && std::fmod(second, 2) != 0;
            r = first < 0 && oddInteger ? -std::pow(-first, 1 / second) : std::pow(first, 1 / second);
        } else if (name == L"fmod") r = std::fmod(first, second);
        else return std::nullopt;
    } else return std::nullopt;
    if (!std::isfinite(r)) return std::nullopt;
    return r;
}

struct Value {
    double amount;
    bool percent = false;
    double effective() const { return percent ? amount / 100 : amount; }
};

// A Pratt parser, as CalcExpressionParser: + - bind 10, * / mod of 20, unary minus 25, ^ 30 (right).
struct Parser {
    const std::vector<Token>& tokens;
    size_t pos = 0;
    int operations = 0;

    const Token* current() const { return pos < tokens.size() ? &tokens[pos] : nullptr; }
    bool isOp(wchar_t op, size_t at) const {
        return at < tokens.size() && tokens[at].kind == Token::Op && tokens[at].op == op;
    }

    std::optional<Value> expression(int minPower) {
        auto left = operand();
        if (!left || !std::isfinite(left->effective())) return std::nullopt;
        while (const Token* t = current()) {
            wchar_t op = 0;
            int power = 0, rightPower = 0;
            bool consumes = true;
            if (t->kind == Token::Op) {
                switch (t->op) {
                case '+': case '-': power = 10; break;
                case '*': case '/': case 'm': power = 20; break;
                case '^': power = 30; break;
                }
                if (power) op = t->op;
                else if (t->op == '(') op = '*', power = 20, consumes = false;  // 2(3) is 2 × 3
            } else if (t->kind == Token::Ident) {
                if (t->ident == L"of") op = '*', power = 20;  // "20% of 50"
                else if (!std::isnan(constant(t->ident)) || isUnary(t->ident) || isMulti(t->ident))
                    op = '*', power = 20, consumes = false;  // 2pi, 3 sqrt 4
            }
            if (!op || power < minPower) break;
            rightPower = op == '^' ? power : power + 1;
            if (consumes) ++pos;
            ++operations;
            auto right = expression(rightPower);
            if (!right) return std::nullopt;
            auto combined = apply(op, *left, *right);
            if (!combined || !std::isfinite(combined->effective())) return std::nullopt;
            left = combined;
        }
        return left;
    }

    static std::optional<Value> apply(wchar_t op, Value l, Value r) {
        switch (op) {
        case '+': case '-': {
            double direction = op == '+' ? 1 : -1;
            // `100 + 10%` is 110: a percent added or taken off scales the left side.
            if (r.percent) return Value{l.effective() * (1 + direction * r.amount / 100)};
            return Value{l.effective() + direction * r.effective()};
        }
        case '*': return Value{l.effective() * r.effective()};
        case '/':
            if (r.effective() == 0) return std::nullopt;
            return Value{l.effective() / r.effective()};
        case 'm': return Value{std::fmod(l.effective(), r.effective())};
        case '^': return Value{std::pow(l.effective(), r.effective())};
        }
        return std::nullopt;
    }

    // A prefix, then any postfix % or !.
    std::optional<Value> operand() {
        auto value = prefix();
        while (value && current() && current()->kind == Token::Op) {
            if (current()->op == '%') {
                if (value->percent) return std::nullopt;
                value->percent = true;
            } else if (current()->op == '!') {
                // 170! is the last factorial a double holds.
                double x = value->amount;
                if (value->percent || x < 0 || x != std::round(x) || x > 170) return std::nullopt;
                double f = 1;
                for (double k = 2; k <= x; ++k) f *= k;
                value->amount = f;
            } else break;
            ++pos;
        }
        return value;
    }

    std::optional<Value> prefix() {
        const Token* t = current();
        if (!t) return std::nullopt;
        if (t->kind == Token::Number) {
            ++pos;
            return Value{t->number};
        }
        if (t->kind == Token::Op && (t->op == '-' || t->op == '+')) {
            ++pos;
            auto v = expression(25);
            if (!v) return std::nullopt;
            return t->op == '-' ? Value{-v->effective()} : *v;
        }
        if (t->kind == Token::Op && t->op == '(') {
            ++pos;
            auto v = expression(0);
            if (!v || !isOp(')', pos)) return std::nullopt;
            ++pos;
            return v;
        }
        if (t->kind != Token::Ident) return std::nullopt;
        const std::wstring& name = t->ident;
        if (double c = constant(name); !std::isnan(c)) {
            ++pos;
            return Value{c};
        }
        if (isMulti(name) && isOp('(', pos + 1)) {
            pos += 2;
            std::vector<double> args;
            while (true) {
                auto v = expression(0);
                if (!v) return std::nullopt;
                args.push_back(v->effective());
                if (isOp(',', pos)) { ++pos; continue; }
                if (!isOp(')', pos)) return std::nullopt;
                ++pos;
                break;
            }
            ++operations;
            auto r = evaluate(name, args);
            if (!r) return std::nullopt;
            return Value{*r};
        }
        double out;
        if (isUnary(name)) {
            ++pos;
            auto arg = operand();
            if (!arg) return std::nullopt;
            ++operations;
            unary(name, arg->effective(), out);
            return Value{out};
        }
        return std::nullopt;
    }
};

// Every integer up to 2^53 prints exactly; past that, and for fractions, ten significant digits.
inline std::wstring copyText(double v) {
    if (v == 0) v = 0;  // no "-0"
    wchar_t buf[64];
    if (v == std::trunc(v) && std::fabs(v) <= kMaxExact) swprintf(buf, 64, L"%.0f", v);
    else swprintf(buf, 64, L"%.10g", v);
    return buf;
}

// A `,` every three integer digits; exponent form passes through untouched.
inline std::wstring grouped(const std::wstring& text) {
    if (text.find_first_of(L"eE") != std::wstring::npos) return text;
    size_t sign = text[0] == '-' ? 1 : 0, integer = text.find('.');
    if (integer == std::wstring::npos) integer = text.size();
    std::wstring out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (i > sign && i < integer && (integer - i) % 3 == 0) out += L',';
        out += text[i];
    }
    return out;
}

}  // namespace detail

}  // namespace calc

#include "units.h"

namespace calc {

// The answer to a query that reads as arithmetic; nil for anything else, including a lone number.
inline std::optional<Result> evaluate(const std::wstring& query) {
    if (auto unitsAnswer = units::evaluate(query)) return unitsAnswer;
    if (query.size() > 256) return std::nullopt;
    auto tokens = detail::tokenize(query);
    if (!tokens || tokens->empty()) return std::nullopt;
    detail::Parser parser{*tokens};
    auto value = parser.expression(0);
    if (!value || parser.pos != tokens->size() || !std::isfinite(value->effective())) return std::nullopt;
    // A lone literal or constant reads as an app search, so no answer.
    if (parser.operations == 0 && tokens->size() < 2) return std::nullopt;
    std::wstring copy = detail::copyText(value->effective());
    return Result{detail::grouped(copy), copy};
}

}  // namespace calc
