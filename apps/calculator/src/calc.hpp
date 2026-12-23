// SPDX-License-Identifier: GPL-3.0-or-later
// The calculator's engine, with no drawing: the entry as a string of key codes, the rules for what each key does to
// it, a parser that turns it into a tree (shared by evaluation and typesetting, and tolerant of an entry still being
// typed), evaluation in doubles. Results keep 15 significant digits (so 0.1 + 0.2 is exactly 0.3 and 1 / 3 * 3 is 1)
// and are shown with 12.
//
// Entry codes, one character a key (a result reused in a new entry is one bracketed literal):
//   0-9 .  digits          + - * / ^   operators ('-' is also a sign)      ( )  parentheses
//   ~  the sign of the number after it (the +/- key: ~2 squared is 4, where -2 squared is -4)
//   P  pi    E  e    X  the variable x (a function to graph)
//   S C T R  sin( cos( tan( sqrt(    s c t  asin( acos( atan(    L  ln(    G  log(  (each opens a parenthesis)
//   Q  squared    I  inverse (to the power -1)    %  percent    [-1.5e20]  a number carried over from a result
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace calc {

// ---------------------------------------------------------------------------------------------------------------
// Numbers.

// 12 significant digits, no trailing zeros, "1.5e20" for large and small, never "-0".
inline std::string format(double v) {
    if (v == 0 || std::abs(v) < 1e-300) {
        return "0";
    }
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.12g", v);
    std::string s = buffer;
    const auto e = s.find('e');
    if (e != std::string::npos) {
        std::string mantissa = s.substr(0, e), exponent = s.substr(e + 1);
        const bool negative = exponent[0] == '-';
        size_t start = (exponent[0] == '+' || exponent[0] == '-') ? 1 : 0;
        while (start + 1 < exponent.size() && exponent[start] == '0') {
            start++;
        }
        s = mantissa + "e" + (negative ? "-" : "") + exponent.substr(start);
    }
    if (s == "-0") {
        s = "0";
    }
    return s;
}

// The value as shown (12 digits): the graph's readout and trace steps.
inline double rounded(double v) {
    return std::strtod(format(v).c_str(), nullptr);
}

// The value a result keeps for the next calculation: 15 significant digits, more than are shown, without the
// binary noise of doubles (0.1 + 0.2 is 0.3, 1 / 3 * 3 is 1).
inline std::string exact_text(double v) {
    if (v == 0 || std::abs(v) < 1e-300) {
        return "0";
    }
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.15g", v);
    return buffer;
}

inline double precise(double v) {
    return std::strtod(exact_text(v).c_str(), nullptr);
}

// ---------------------------------------------------------------------------------------------------------------
// The tree.

enum class Kind {
    Num,
    Literal,
    Pi,
    Euler,
    Var,
    Neg,
    Add,
    Sub,
    Mul,
    Implicit,
    Div,
    Pow,
    Func,
    Paren,
    Square,
    Inverse,
    Percent,
    Hole
};

struct Node {
    Kind kind = Kind::Hole;
    std::string text;   // Num/Literal: the digits; Func: its code
    bool closed = true; // Func/Paren: its ')' was typed
    int a = -1, b = -1; // children
};

// A function's code: it opens a parenthesis of its own.
inline bool is_function(char c) {
    return c == 'S' || c == 'C' || c == 'T' || c == 'R' || c == 's' || c == 'c' || c == 't' || c == 'L' || c == 'G';
}

// A constant or the variable: a whole operand in one code.
inline bool is_symbol(char c) {
    return c == 'P' || c == 'E' || c == 'X';
}

class Tree {
public:
    std::vector<Node> nodes;
    int root = -1;

    const Node& operator[](int i) const { return nodes[size_t(i)]; }

    static Tree parse(const std::string& codes) {
        Tree t;
        Parser p{codes, 0, t};
        t.root = p.expr();
        // A ')' with nothing open (the key rules prevent it) is dropped, and so is whatever follows it.
        return t;
    }

private:
    int add(Node n) {
        nodes.push_back(std::move(n));
        return int(nodes.size()) - 1;
    }

    struct Parser {
        const std::string& s;
        size_t at;
        Tree& t;

        char peek() const { return at < s.size() ? s[at] : '\0'; }

        static bool digit(char c) { return (c >= '0' && c <= '9') || c == '.'; }

        static bool starts_primary(char c) {
            return digit(c) || c == '~' || c == '[' || is_symbol(c) || is_function(c) || c == '(';
        }

        int binary(Kind k, int a, int b) {
            Node n;
            n.kind = k;
            n.a = a;
            n.b = b;
            return t.add(n);
        }

        int expr() {
            int left = term();
            while (peek() == '+' || peek() == '-') {
                const Kind k = peek() == '+' ? Kind::Add : Kind::Sub;
                at++;
                left = binary(k, left, term());
            }
            return left;
        }

        int term() {
            int left = unary();
            for (;;) {
                if (peek() == '*' || peek() == '/') {
                    const Kind k = peek() == '*' ? Kind::Mul : Kind::Div;
                    at++;
                    left = binary(k, left, unary());
                } else if (starts_primary(peek())) {
                    left = binary(Kind::Implicit, left, power());
                } else {
                    break;
                }
            }
            return left;
        }

        int unary() {
            if (peek() == '-') {
                at++;
                return binary(Kind::Neg, unary(), -1);
            }
            return power();
        }

        int power() {
            int base = postfix();
            if (peek() == '^') {
                at++;
                return binary(Kind::Pow, base, unary());
            }
            return base;
        }

        int postfix() {
            int p = primary();
            while (peek() == 'Q' || peek() == 'I' || peek() == '%') {
                const char c = s[at++];
                p = binary(c == 'Q' ? Kind::Square : c == 'I' ? Kind::Inverse : Kind::Percent, p, -1);
            }
            return p;
        }

        int primary() {
            const char c = peek();
            Node n;
            if (digit(c) || c == '~') {
                n.kind = Kind::Num;
                if (c == '~') {
                    at++, n.text = "-";
                }
                while (digit(peek())) {
                    n.text += s[at++];
                }
                return t.add(n);
            }
            if (c == '[') {
                n.kind = Kind::Literal;
                at++;
                while (at < s.size() && s[at] != ']') {
                    n.text += s[at++];
                }
                if (peek() == ']') {
                    at++;
                }
                return t.add(n);
            }
            if (is_symbol(c)) {
                at++;
                n.kind = c == 'P' ? Kind::Pi : c == 'E' ? Kind::Euler : Kind::Var;
                return t.add(n);
            }
            if (is_function(c) || c == '(') {
                at++;
                n.kind = c == '(' ? Kind::Paren : Kind::Func;
                n.text = std::string(1, c);
                n.a = expr();
                n.closed = peek() == ')';
                if (n.closed) {
                    at++;
                }
                return t.add(n);
            }
            return t.add(n); // a hole: an operand still to come
        }
    };
};

// ---------------------------------------------------------------------------------------------------------------
// Evaluation.

enum class Error {
    None,
    Incomplete,
    DivideByZero,
    Domain,
    Overflow
};

inline const char* error_text(Error e) {
    switch (e) {
    case Error::Incomplete:
        return "Finish the calculation first";
    case Error::DivideByZero:
        return "Cannot divide by zero";
    case Error::Domain:
        return "Not defined for that number";
    case Error::Overflow:
        return "Too large to show";
    default:
        return "";
    }
}

struct Eval {
    const Tree& t;
    double x = 0;
    bool degrees = true;
    Error error = Error::None;

    double fail(Error e) {
        if (error == Error::None) {
            error = e;
        }
        return NAN;
    }

    double trig(char f, double v) {
        double r = 0;
        if (degrees) {
            // Exact at the angles people type: sin 180 is 0, tan 90 is undefined.
            const double m = std::fmod(v, 360.0), q = std::fmod(m, 90.0);
            if (q == 0) {
                const int k = ((int(m / 90) % 4) + 4) % 4; // 0, 90, 180, 270
                if (f == 'S') {
                    return k == 1 ? 1 : k == 3 ? -1 : 0;
                }
                if (f == 'C') {
                    return k == 0 ? 1 : k == 2 ? -1 : 0;
                }
                if (k == 1 || k == 3) {
                    return fail(Error::Domain);
                }
                return 0;
            }
            v = v * M_PI / 180;
        }
        r = f == 'S' ? std::sin(v) : f == 'C' ? std::cos(v) : std::tan(v);
        if (std::abs(r) < 1e-14) {
            r = 0;
        }
        return r;
    }

    double function(char f, double v) {
        switch (f) {
        case 'R':
            return v < 0 ? fail(Error::Domain) : std::sqrt(v);
        case 'L':
        case 'G':
            return !(v > 0) ? fail(Error::Domain) : f == 'L' ? std::log(v) : std::log10(v);
        case 's':
        case 'c':
        case 't': {
            if (f != 't' && !(std::abs(v) <= 1)) {
                return fail(Error::Domain);
            }
            const double r = f == 's' ? std::asin(v) : f == 'c' ? std::acos(v) : std::atan(v);
            return degrees ? r * 180 / M_PI : r;
        }
        default:
            return trig(f, v);
        }
    }

    // A sum or a difference to the 15 digits of its larger side: what is left when two numbers cancel is otherwise
    // the noise of doubles (0.1 + 0.2 - 0.3 is 0, 10 - 9.9 is 0.1). Whole numbers are exact as they are.
    static double sum(double l, double r) {
        const double v = l + r, big = std::max(std::abs(l), std::abs(r));
        if (v == 0 || std::abs(v) >= big || !std::isfinite(v) || big < 1e-280 ||
            (big < 9e15 && l == std::floor(l) && r == std::floor(r))) {
            return v;
        }
        const double unit = std::pow(10, std::floor(std::log10(big)) - 14);
        return std::round(v / unit) * unit;
    }

    double operator()(int i) {
        if (i < 0) {
            return fail(Error::Incomplete);
        }
        const Node& n = t[i];
        switch (n.kind) {
        case Kind::Num:
        case Kind::Literal: {
            if (n.text.empty() || n.text == "." || n.text == "-" || n.text == "-.") {
                return fail(Error::Incomplete);
            }
            return std::strtod(n.text.c_str(), nullptr);
        }
        case Kind::Pi:
            return M_PI;
        case Kind::Euler:
            return M_E;
        case Kind::Var:
            return x;
        case Kind::Hole:
            return fail(Error::Incomplete);
        case Kind::Neg:
            return -(*this)(n.a);
        case Kind::Add:
        case Kind::Sub: {
            const double l = (*this)(n.a);
            double r = (*this)(n.b);
            // 200 + 10% is 220: a percentage added or taken away is a share of what it is added to.
            if (t[n.b].kind == Kind::Percent) {
                r = l * r;
            }
            return sum(l, n.kind == Kind::Add ? r : -r);
        }
        case Kind::Mul:
        case Kind::Implicit:
            return (*this)(n.a) * (*this)(n.b);
        case Kind::Div: {
            const double l = (*this)(n.a), r = (*this)(n.b);
            if (r == 0) {
                return fail(Error::DivideByZero);
            }
            return l / r;
        }
        case Kind::Pow: {
            const double base = (*this)(n.a), power = (*this)(n.b);
            if (base == 0 && power < 0) {
                return fail(Error::DivideByZero);
            }
            const double r = std::pow(base, power);
            return std::isnan(r) ? fail(Error::Domain) : r;
        }
        case Kind::Square: {
            const double v = (*this)(n.a);
            return v * v;
        }
        case Kind::Inverse: {
            const double v = (*this)(n.a);
            if (v == 0) {
                return fail(Error::DivideByZero);
            }
            return 1 / v;
        }
        case Kind::Percent:
            return (*this)(n.a) / 100;
        case Kind::Paren:
            return (*this)(n.a);
        case Kind::Func:
            return function(n.text[0], (*this)(n.a));
        }
        return fail(Error::Incomplete);
    }
};

struct Result {
    double value = NAN;
    Error error = Error::Incomplete;

    bool ok() const { return error == Error::None; }
};

inline Result evaluate(const std::string& codes, bool degrees, double x = 0) {
    if (codes.empty()) {
        return {};
    }
    const Tree t = Tree::parse(codes);
    Eval e{t, x, degrees};
    const double v = e(t.root);
    if (e.error != Error::None) {
        return {NAN, e.error};
    }
    if (std::isinf(v) || std::abs(v) > 1e300) {
        return {NAN, Error::Overflow};
    }
    if (std::isnan(v)) {
        return {NAN, Error::Domain};
    }
    return {precise(v), Error::None};
}

// ---------------------------------------------------------------------------------------------------------------
// The keys' rules.

inline bool is_operator(char c) {
    return c == '+' || c == '-' || c == '*' || c == '/' || c == '^';
}

inline bool opens(char c) {
    return c == '(' || is_function(c);
}

// The entry ends with a whole operand (a number, a constant, a closed group, a postfix).
inline bool ends_operand(const std::string& s) {
    if (s.empty()) {
        return false;
    }
    const char c = s.back();
    return (c >= '0' && c <= '9') || c == '.' || c == ']' || is_symbol(c) || c == ')' || c == 'Q' || c == 'I' ||
           c == '%';
}

inline int open_count(const std::string& s) {
    int n = 0;
    bool literal = false;
    for (char c : s) {
        if (c == '[') {
            literal = true;
        } else if (c == ']') {
            literal = false;
        } else if (!literal && opens(c)) {
            n++;
        } else if (!literal && c == ')') {
            n--;
        }
    }
    return n;
}

inline std::string literal(double v) {
    return "[" + exact_text(v) + "]";
}

// Where the last operand starts (its postfixes included); npos when the entry does not end with one.
inline size_t last_operand(const std::string& s) {
    if (!ends_operand(s)) {
        return std::string::npos;
    }
    size_t i = s.size();
    while (i > 0 && (s[i - 1] == 'Q' || s[i - 1] == 'I' || s[i - 1] == '%')) {
        i--;
    }
    if (i == 0) {
        return std::string::npos;
    }
    const char c = s[i - 1];
    if ((c >= '0' && c <= '9') || c == '.') {
        while (i > 0 && ((s[i - 1] >= '0' && s[i - 1] <= '9') || s[i - 1] == '.')) {
            i--;
        }
        if (i > 0 && s[i - 1] == '~') {
            i--; // its sign belongs to it
        }
        return i;
    }
    if (c == ']') {
        return s.rfind('[', i - 1);
    }
    if (is_symbol(c)) {
        return i - 1;
    }
    if (c == ')') {
        int depth = 0;
        for (size_t j = i; j-- > 0;) {
            if (s[j] == ']') {
                j = s.rfind('[', j);
                if (j == std::string::npos) {
                    return std::string::npos;
                }
                continue;
            }
            if (s[j] == ')') {
                depth++;
            } else if (opens(s[j]) && --depth == 0) {
                return j;
            }
        }
    }
    return std::string::npos;
}

struct Line {
    std::string expr;   // entry codes as typed
    std::string result; // format()ed
    std::string at_x;   // the x it was worked out at, for an entry with x in it
    double value = 0;   // the result as kept (15 digits), what A on the tape brings back
};

// The calculator's state between keys.
struct Machine {
    std::string entry; // being typed
    std::string shown; // the last result, shown big while nothing new is typed ("" when none)
    double ans = 0;    // the last result's value (15 digits)
    bool has_ans = false;
    double memory = 0;
    bool degrees = true;
    double trace_x = 0;     // where the graph's cursor is
    std::string graph;      // the last entry with x in it, kept on the graph after =
    std::vector<Line> tape; // oldest first
    static constexpr size_t tape_limit = 200;
    std::string repeat;  // what = again does to the result: the last operation ("+[3]"), "" when none
    int lines_added = 0; // counts every line = puts on the tape
    Error last_error = Error::None;

    // The value the last result stands for, as entry codes.
    std::string ans_codes() const { return has_ans ? literal(ans) : "0"; }

    // Before an operator or a postfix on an empty entry, the result on show carries on. A result cleared away is
    // gone: the operator then works on 0.
    void carry() {
        if (entry.empty() && !shown.empty()) {
            entry = ans_codes();
        }
        shown.clear();
    }

    void start_fresh() {
        if (!shown.empty()) {
            entry.clear();
        }
        shown.clear();
    }

    // A value put into the entry (a tape line, the memory): after an operator or an opening it is the next operand;
    // otherwise it replaces the last operand (a number typed, a value put in before).
    void put_value(const std::string& codes) {
        start_fresh();
        const size_t start = last_operand(entry);
        if (start != std::string::npos) {
            entry.erase(start);
        }
        if (ends_operand(entry)) {
            entry += '*';
        }
        entry += codes;
    }

    // One key: a code above, or '=' equals, '<' delete, 'A' clear, 'N' change sign, 'D' degrees/radians,
    // 'M' memory add, 'm' memory recall, 'K' memory clear. Returns false when the key did nothing.
    bool press(char k) {
        last_error = Error::None;
        if ((k >= '0' && k <= '9') || k == '.') {
            start_fresh();
            if (!entry.empty()) {
                const char back = entry.back();
                if (back == ']') { // a value put in: a digit starts a new number in its place
                    entry.erase(entry.rfind('['));
                    if (ends_operand(entry)) {
                        entry += '*';
                    }
                } else if (back == ')' || is_symbol(back) || back == '%' || back == 'Q' || back == 'I') {
                    entry += '*'; // a digit after a whole operand multiplies, and shows it
                }
            }
            if (k == '.') {
                size_t run = entry.size();
                while (run > 0 && ((entry[run - 1] >= '0' && entry[run - 1] <= '9') || entry[run - 1] == '.')) {
                    run--;
                }
                if (entry.find('.', run) != std::string::npos) {
                    return false;
                }
                if (entry.empty() || !(entry.back() >= '0' && entry.back() <= '9')) {
                    entry += '0';
                }
            }
            entry += k;
            return true;
        }
        if (is_operator(k)) {
            carry();
            if (entry.empty()) {
                if (k == '-') {
                    entry = "-";
                    return true;
                }
                entry = "0";
            }
            const char last = entry.back();
            if (last == '~') {
                return false;
            }
            if (opens(last)) {
                if (k != '-') {
                    return false;
                }
                entry += k;
                return true;
            }
            if (is_operator(last)) {
                // A sign after times, divide or power; otherwise the new operator replaces the old.
                if (k == '-' && (last == '*' || last == '/' || last == '^')) {
                    entry += k;
                    return true;
                }
                entry.pop_back();
                if (!entry.empty() && is_operator(entry.back())) {
                    entry.pop_back(); // "2*-" then "+"
                }
                if (entry.empty() || opens(entry.back())) {
                    if (k == '-') {
                        entry += k;
                    }
                    return true;
                }
            }
            entry += k;
            return true;
        }
        if (opens(k) || is_symbol(k)) {
            start_fresh();
            entry += k;
            return true;
        }
        if (k == ')') {
            if (open_count(entry) <= 0 || !ends_operand(entry)) {
                return false;
            }
            entry += k;
            return true;
        }
        if (k == 'Q' || k == 'I' || k == '%') {
            carry();
            if (entry.empty()) {
                entry = "0";
            }
            if (!ends_operand(entry)) {
                return false;
            }
            entry += k;
            return true;
        }
        switch (k) {
        case '=':
            return equals();
        case '<':
            if (!shown.empty()) {
                shown.clear();
                return true;
            }
            if (entry.empty()) {
                return false;
            }
            if (entry.back() == ']') {
                entry.erase(entry.rfind('['));
            } else {
                entry.pop_back();
            }
            if (!entry.empty() && entry.back() == '~') {
                entry.pop_back(); // a sign with no number left
            }
            return true;
        case 'A':
            if (!entry.empty() || !shown.empty()) {
                entry.clear();
                shown.clear();
                repeat.clear();
                return true;
            }
            if (!graph.empty()) { // a second clear takes the graph away too
                graph.clear();
                return true;
            }
            return false;
        case 'N':
            return negate();
        case 'D':
            degrees = !degrees;
            return true;
        case 'M':
        case 'K':
        case 'm':
            return memory_key(k);
        default:
            return false;
        }
    }

    bool negate() {
        carry();
        if (entry.empty()) {
            entry = "-";
            return true;
        }
        if (entry == "-") {
            entry.clear();
            return true;
        }
        const size_t start = last_operand(entry);
        if (start == std::string::npos) {
            // After an operator: a sign for the number to come.
            if (is_operator(entry.back()) && entry.back() != '-') {
                entry += '-';
            } else if (entry.back() == '-' && entry.size() >= 2 &&
                       (is_operator(entry[entry.size() - 2]) || opens(entry[entry.size() - 2]))) {
                entry.pop_back();
            } else if (opens(entry.back())) {
                entry += '-';
            } else {
                return false;
            }
            return true;
        }
        const bool postfix = entry.back() == 'Q' || entry.back() == 'I' || entry.back() == '%';
        if (entry[start] == '[' && !postfix) { // a carried result: flip its own sign
            if (entry[start + 1] == '-') {
                entry.erase(start + 1, 1);
            } else {
                entry.insert(start + 1, "-");
            }
            return true;
        }
        if (entry[start] == '~' && !postfix) { // a signed number: the sign goes
            entry.erase(start, 1);
            return true;
        }
        const bool number = (entry[start] >= '0' && entry[start] <= '9') || entry[start] == '.';
        // With a square, an inverse or a percent on it the sign goes before the whole of it: +/- on 3 squared is -9.
        if (start > 0) {
            const char before = entry[start - 1];
            const bool sign = before == '-' && (start == 1 || is_operator(entry[start - 2]) || opens(entry[start - 2]));
            if (sign) {
                entry.erase(start - 1, 1);
            } else if (number && !postfix) {
                entry.insert(start, "~"); // the number itself turns negative
            } else if (before == '+') {
                entry[start - 1] = '-';
            } else if (before == '-') {
                entry[start - 1] = '+';
            } else if (ends_operand(entry.substr(0, start))) {
                entry.insert(start, "*-"); // 2x turns into 2 times -x, not 2 - x
            } else {
                entry.insert(start, "-");
            }
        } else {
            entry.insert(0, number && !postfix ? "~" : "-");
        }
        return true;
    }

    // The value the memory keys use: the entry when it is a whole calculation, else the result on show.
    Result current() const {
        if (!entry.empty()) {
            std::string e = entry;
            for (int n = open_count(e); n > 0; n--) {
                e += ')';
            }
            return evaluate(e, degrees, trace_x);
        }
        if (!shown.empty()) {
            return {ans, Error::None};
        }
        return {};
    }

    bool memory_key(char k) {
        if (k == 'K') {
            if (memory == 0) {
                return false;
            }
            memory = 0;
            return true;
        }
        if (k == 'm') {
            put_value(literal(memory));
            return true;
        }
        const Result r = current();
        if (!r.ok()) {
            last_error = r.error;
            return false;
        }
        memory = precise(memory + r.value);
        // What was added shows as a result, so the next digit starts a new number.
        if (!entry.empty()) {
            ans = r.value;
            has_ans = true;
            shown = format(r.value);
            entry.clear();
            repeat.clear(); // = again would repeat a calculation before this one
        }
        return true;
    }

    bool has_x(const std::string& s) const {
        bool literal_on = false;
        for (char c : s) {
            if (c == '[') {
                literal_on = true;
            } else if (c == ']') {
                literal_on = false;
            } else if (c == 'X' && !literal_on) {
                return true;
            }
        }
        return false;
    }

    // A number alone (typed, signed or put in): = shows it and leaves the tape alone.
    static bool bare(const std::string& s) {
        if (s.empty()) {
            return false;
        }
        if (s.front() == '[') {
            return s.find(']') == s.size() - 1;
        }
        return s.find_first_not_of("0123456789.~") == std::string::npos;
    }

    bool equals() {
        // A trailing operator has nothing to work on yet: 8 - = is 8.
        while (!entry.empty() && is_operator(entry.back())) {
            entry.pop_back();
        }
        if (entry.empty()) {
            // = again: the last operation once more on the result (7 + 3 = = is 13).
            if (shown.empty() || repeat.empty() || !has_ans) {
                return false;
            }
            entry = ans_codes() + repeat;
        }
        std::string e = entry;
        for (int n = open_count(e); n > 0; n--) {
            e += ')';
        }
        const Result r = evaluate(e, degrees, trace_x);
        if (!r.ok()) {
            last_error = r.error;
            return false;
        }
        ans = r.value;
        has_ans = true;
        shown = format(r.value);
        entry.clear();
        if (bare(e)) {
            repeat.clear();
            return true;
        }
        remember_repeat(e);
        Line line{e, shown, has_x(e) ? format(trace_x) : "", r.value};
        if (has_x(e)) {
            graph = e;
        }
        tape.push_back(line);
        if (tape.size() > tape_limit) {
            tape.erase(tape.begin());
        }
        lines_added++;
        return true;
    }

    // The outermost operation of a calculation and the value it worked with, for = again.
    void remember_repeat(const std::string& e) {
        repeat.clear();
        if (has_x(e)) {
            return;
        }
        const Tree t = Tree::parse(e);
        if (t.root < 0) {
            return;
        }
        const Node& n = t[t.root];
        char op = 0;
        switch (n.kind) {
        case Kind::Add:
            op = '+';
            break;
        case Kind::Sub:
            op = '-';
            break;
        case Kind::Mul:
        case Kind::Implicit:
            op = '*';
            break;
        case Kind::Div:
            op = '/';
            break;
        case Kind::Pow:
            op = '^';
            break;
        default:
            return;
        }
        Eval ev{t, trace_x, degrees};
        const double l = ev(n.a);
        double r = ev(n.b);
        if ((op == '+' || op == '-') && t[n.b].kind == Kind::Percent) {
            r = l * r; // 200 + 10%: + 20 again
        }
        if (ev.error != Error::None || !std::isfinite(r)) {
            return;
        }
        repeat = std::string(1, op) + literal(precise(r));
    }

    // The function the top screen graphs: the entry while it has x in it, else the last one worked out until
    // something else is typed.
    std::string graphed() const {
        if (has_x(entry)) {
            return entry;
        }
        if (entry.empty() && !graph.empty()) {
            return graph;
        }
        return "";
    }
};

} // namespace calc
