#include "json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace json {

namespace {

struct Parser {
    Doc* doc;
    const char* p;
    const char* begin;
    const char* end;
    bool failed = false;
    u32 depth = 0;

    void fail(const char* what) {
        if (failed) return;
        failed = true;
        u32 line = 1, col = 1;
        for (const char* q = begin; q < p && q < end; q++) {
            if (*q == '\n') {
                line++;
                col = 1;
            } else {
                col++;
            }
        }
        doc->error.clear();
        doc->error.appendf("%s at line %u, column %u", what, line, col);
    }

    void skip_ws() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    }

    bool match(const char* word) {
        usize n = strlen(word);
        if ((usize)(end - p) >= n && memcmp(p, word, n) == 0) {
            p += n;
            return true;
        }
        return false;
    }

    static int hex_digit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool read_hex4(u32* out) {
        if (end - p < 4) return false;
        u32 v = 0;
        for (int i = 0; i < 4; i++) {
            int d = hex_digit(p[i]);
            if (d < 0) return false;
            v = (v << 4) | (u32)d;
        }
        p += 4;
        *out = v;
        return true;
    }

    // Parses a string starting at the opening quote.
    bool parse_string(Str* out) {
        p++;  // opening quote
        // Fast path: no escapes.
        const char* start = p;
        while (p < end && *p != '"' && *p != '\\') {
            if ((u8)*p < 0x20) {
                fail("Control character in string");
                return false;
            }
            p++;
        }
        if (p < end && *p == '"') {
            *out = doc->arena.copy_str(Str(start, (usize)(p - start)));
            p++;
            return true;
        }
        StrBuf tmp;
        tmp.append(Str(start, (usize)(p - start)));
        while (p < end && *p != '"') {
            char c = *p;
            if ((u8)c < 0x20) {
                fail("Control character in string");
                return false;
            }
            if (c != '\\') {
                tmp.append_char(c);
                p++;
                continue;
            }
            p++;
            if (p >= end) break;
            char e = *p++;
            switch (e) {
                case '"': tmp.append_char('"'); break;
                case '\\': tmp.append_char('\\'); break;
                case '/': tmp.append_char('/'); break;
                case 'b': tmp.append_char('\b'); break;
                case 'f': tmp.append_char('\f'); break;
                case 'n': tmp.append_char('\n'); break;
                case 'r': tmp.append_char('\r'); break;
                case 't': tmp.append_char('\t'); break;
                case 'u': {
                    u32 cp;
                    if (!read_hex4(&cp)) {
                        fail("Bad \\u escape");
                        return false;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        u32 lo;
                        if (end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                            p += 2;
                            if (!read_hex4(&lo) || lo < 0xDC00 || lo > 0xDFFF) {
                                fail("Bad surrogate pair");
                                return false;
                            }
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            cp = 0xFFFD;
                        }
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        cp = 0xFFFD;
                    }
                    tmp.append_codepoint(cp);
                    break;
                }
                default: fail("Unknown escape"); return false;
            }
        }
        if (p >= end) {
            fail("Unterminated string");
            return false;
        }
        p++;  // closing quote
        *out = doc->arena.copy_str(tmp.str());
        return true;
    }

    bool parse_number(f64* out) {
        const char* start = p;
        if (p < end && *p == '-') p++;
        if (p >= end || !(*p >= '0' && *p <= '9')) {
            fail("Bad number");
            return false;
        }
        if (*p == '0') {
            p++;
        } else {
            while (p < end && *p >= '0' && *p <= '9') p++;
        }
        if (p < end && *p == '.') {
            p++;
            if (p >= end || !(*p >= '0' && *p <= '9')) {
                fail("Bad number");
                return false;
            }
            while (p < end && *p >= '0' && *p <= '9') p++;
        }
        if (p < end && (*p == 'e' || *p == 'E')) {
            p++;
            if (p < end && (*p == '+' || *p == '-')) p++;
            if (p >= end || !(*p >= '0' && *p <= '9')) {
                fail("Bad number");
                return false;
            }
            while (p < end && *p >= '0' && *p <= '9') p++;
        }
        char buf[64];
        usize n = (usize)(p - start);
        if (n >= sizeof(buf)) {
            fail("Number too long");
            return false;
        }
        memcpy(buf, start, n);
        buf[n] = '\0';
        *out = strtod(buf, nullptr);
        return true;
    }

    Value* parse_value() {
        skip_ws();
        if (p >= end) {
            fail("Unexpected end of text");
            return nullptr;
        }
        if (++depth > 200) {
            fail("Nesting too deep");
            return nullptr;
        }
        Value* v = doc->arena.make<Value>();
        char c = *p;
        if (c == '{') {
            v->type = Type::Object;
            p++;
            skip_ws();
            Value* tail = nullptr;
            if (p < end && *p == '}') {
                p++;
            } else {
                for (;;) {
                    skip_ws();
                    if (p >= end || *p != '"') {
                        fail("Expected a member name");
                        return nullptr;
                    }
                    Str key;
                    if (!parse_string(&key)) return nullptr;
                    skip_ws();
                    if (p >= end || *p != ':') {
                        fail("Expected ':'");
                        return nullptr;
                    }
                    p++;
                    Value* child = parse_value();
                    if (!child) return nullptr;
                    child->key = key;
                    if (tail) tail->next = child; else v->first = child;
                    tail = child;
                    v->count++;
                    skip_ws();
                    if (p < end && *p == ',') {
                        p++;
                        continue;
                    }
                    if (p < end && *p == '}') {
                        p++;
                        break;
                    }
                    fail("Expected ',' or '}'");
                    return nullptr;
                }
            }
        } else if (c == '[') {
            v->type = Type::Array;
            p++;
            skip_ws();
            Value* tail = nullptr;
            if (p < end && *p == ']') {
                p++;
            } else {
                for (;;) {
                    Value* child = parse_value();
                    if (!child) return nullptr;
                    if (tail) tail->next = child; else v->first = child;
                    tail = child;
                    v->count++;
                    skip_ws();
                    if (p < end && *p == ',') {
                        p++;
                        continue;
                    }
                    if (p < end && *p == ']') {
                        p++;
                        break;
                    }
                    fail("Expected ',' or ']'");
                    return nullptr;
                }
            }
        } else if (c == '"') {
            v->type = Type::String;
            if (!parse_string(&v->string)) return nullptr;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            v->type = Type::Number;
            if (!parse_number(&v->number)) return nullptr;
        } else if (match("true")) {
            v->type = Type::Bool;
            v->boolean = true;
        } else if (match("false")) {
            v->type = Type::Bool;
            v->boolean = false;
        } else if (match("null")) {
            v->type = Type::Null;
        } else {
            fail("Unexpected character");
            return nullptr;
        }
        depth--;
        return v;
    }
};

}  // namespace

bool parse(Doc* doc, Str text) {
    doc->arena.reset();
    doc->root = nullptr;
    doc->error.clear();
    Parser ps;
    ps.doc = doc;
    ps.begin = ps.p = text.ptr;
    ps.end = text.ptr + text.len;
    // Skip a UTF-8 byte order mark.
    if (text.len >= 3 && (u8)text.ptr[0] == 0xEF && (u8)text.ptr[1] == 0xBB && (u8)text.ptr[2] == 0xBF) ps.p += 3;
    Value* root = ps.parse_value();
    if (!root || ps.failed) return false;
    ps.skip_ws();
    if (ps.p != ps.end) {
        ps.fail("Unexpected text after the value");
        return false;
    }
    doc->root = root;
    return true;
}

const Value* find(const Value* object, Str key) {
    if (!object || object->type != Type::Object) return nullptr;
    for (const Value* c = object->first; c; c = c->next)
        if (str_eq(c->key, key)) return c;
    return nullptr;
}

const Value* at(const Value* array, u32 index) {
    if (!array || array->type != Type::Array) return nullptr;
    const Value* c = array->first;
    for (u32 i = 0; c && i < index; i++) c = c->next;
    return c;
}

f64 get_num(const Value* object, Str key, f64 def) {
    const Value* v = find(object, key);
    return (v && v->type == Type::Number) ? v->number : def;
}

f32 get_f32(const Value* object, Str key, f32 def) { return (f32)get_num(object, key, (f64)def); }

i32 get_int(const Value* object, Str key, i32 def) {
    f64 v = get_num(object, key, (f64)def);
    if (v < -2147483648.0 || v > 2147483647.0) return def;
    return (i32)v;
}

bool get_bool(const Value* object, Str key, bool def) {
    const Value* v = find(object, key);
    return (v && v->type == Type::Bool) ? v->boolean : def;
}

Str get_str(const Value* object, Str key, Str def) {
    const Value* v = find(object, key);
    return (v && v->type == Type::String) ? v->string : def;
}

const Value* get_object(const Value* object, Str key) {
    const Value* v = find(object, key);
    return (v && v->type == Type::Object) ? v : nullptr;
}

const Value* get_array(const Value* object, Str key) {
    const Value* v = find(object, key);
    return (v && v->type == Type::Array) ? v : nullptr;
}

// ---------------------------------------------------------------------------------------------
// Writer

void format_number(f64 v, StrBuf* out) {
    if (isnan(v) || isinf(v)) {
        out->append("0");  // JSON has no NaN / infinity
        return;
    }
    if (v == 0.0) {
        out->append("0");
        return;
    }
    if (v == floor(v) && fabs(v) < 1e15) {
        out->appendf("%.0f", v);
        return;
    }
    char buf[40];
    for (int prec = 1; prec <= 17; prec++) {
        snprintf(buf, sizeof(buf), "%.*g", prec, v);
        if (strtod(buf, nullptr) == v) break;
    }
    out->append(buf);
}

void escape_string(Str s, StrBuf* out) {
    out->append_char('"');
    usize run = 0;
    for (usize i = 0; i < s.len; i++) {
        u8 c = (u8)s.ptr[i];
        const char* esc = nullptr;
        char tmp[8];
        switch (c) {
            case '"': esc = "\\\""; break;
            case '\\': esc = "\\\\"; break;
            case '\n': esc = "\\n"; break;
            case '\r': esc = "\\r"; break;
            case '\t': esc = "\\t"; break;
            case '\b': esc = "\\b"; break;
            case '\f': esc = "\\f"; break;
            default:
                if (c < 0x20) {
                    snprintf(tmp, sizeof(tmp), "\\u%04x", c);
                    esc = tmp;
                }
        }
        if (esc) {
            out->append(Str(s.ptr + run, i - run));
            out->append(esc);
            run = i + 1;
        }
    }
    out->append(Str(s.ptr + run, s.len - run));
    out->append_char('"');
}

void Writer::newline() {
    if (!pretty) return;
    out->append_char('\n');
    for (u32 i = 0; i < depth; i++) out->append("  ");
}

void Writer::before_value() {
    if (after_key) {
        after_key = false;
        return;
    }
    if (depth == 0) return;
    if (!first_in_scope[depth]) out->append_char(',');
    first_in_scope[depth] = false;
    newline();
}

void Writer::begin_object() {
    before_value();
    out->append_char('{');
    depth++;
    ASSERT(depth < 64);
    first_in_scope[depth] = true;
}

void Writer::end_object() {
    bool empty = first_in_scope[depth];
    depth--;
    if (!empty) newline();
    out->append_char('}');
}

void Writer::begin_array() {
    before_value();
    out->append_char('[');
    depth++;
    ASSERT(depth < 64);
    first_in_scope[depth] = true;
}

void Writer::end_array() {
    bool empty = first_in_scope[depth];
    depth--;
    if (!empty) newline();
    out->append_char(']');
}

void Writer::key(Str k) {
    before_value();
    escape_string(k, out);
    out->append(pretty ? ": " : ":");
    after_key = true;
}

void Writer::null() {
    before_value();
    out->append("null");
}

void Writer::boolean(bool v) {
    before_value();
    out->append(v ? "true" : "false");
}

void Writer::number(f64 v) {
    before_value();
    format_number(v, out);
}

void Writer::string(Str v) {
    before_value();
    escape_string(v, out);
}

}  // namespace json
