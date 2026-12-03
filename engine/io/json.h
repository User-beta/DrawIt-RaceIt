// JSON reader (to a tree allocated in an arena) and writer.
#pragma once

#include "../base/arena.h"
#include "../base/str.h"

namespace json {

enum class Type : u8 { Null, Bool, Number, String, Array, Object };

struct Value {
    Type type = Type::Null;
    bool boolean = false;
    f64 number = 0.0;
    Str string;               // String: decoded UTF-8 text
    Str key;                  // name, when this value is an object member
    Value* first = nullptr;   // first child (Array / Object)
    Value* next = nullptr;    // next sibling
    u32 count = 0;            // number of children

    bool is_null() const { return type == Type::Null; }
    bool is_object() const { return type == Type::Object; }
    bool is_array() const { return type == Type::Array; }
};

struct Doc {
    Arena arena;
    Value* root = nullptr;
    StrBuf error;  // message with line and column when parse() fails
};

bool parse(Doc* doc, Str text);

// Lookups return null / the default when the key is missing or has another type.
const Value* find(const Value* object, Str key);
const Value* at(const Value* array, u32 index);
f64 get_num(const Value* object, Str key, f64 def);
f32 get_f32(const Value* object, Str key, f32 def);
i32 get_int(const Value* object, Str key, i32 def);
bool get_bool(const Value* object, Str key, bool def);
Str get_str(const Value* object, Str key, Str def);
const Value* get_object(const Value* object, Str key);
const Value* get_array(const Value* object, Str key);

struct Writer {
    StrBuf* out = nullptr;
    bool pretty = true;
    u32 depth = 0;
    bool first_in_scope[64] = {};
    bool after_key = false;

    explicit Writer(StrBuf* o, bool pretty_print = true) : out(o), pretty(pretty_print) {}

    void begin_object();
    void end_object();
    void begin_array();
    void end_array();
    void key(Str k);
    void null();
    void boolean(bool v);
    void number(f64 v);
    void string(Str v);

    // object member shortcuts
    void field(Str k, f64 v) { key(k); number(v); }
    void field(Str k, i32 v) { key(k); number((f64)v); }
    void field(Str k, f32 v) { key(k); number((f64)v); }
    void field(Str k, bool v) { key(k); boolean(v); }
    void field(Str k, Str v) { key(k); string(v); }
    void field(Str k, const char* v) { key(k); string(Str(v)); }

  private:
    void before_value();
    void newline();
};

// Shortest decimal text that reads back as exactly the same double.
void format_number(f64 v, StrBuf* out);
void escape_string(Str s, StrBuf* out);

}  // namespace json
