// ShizukaProtect - JSON document model for the inspect/serve layer.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace shzx {

class Json {
public:
    enum Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : t_(Bool), b_(b) {}
    Json(int v) : t_(Number), s_(std::to_string(v)) {}
    Json(long v) : t_(Number), s_(std::to_string(v)) {}
    Json(long long v) : t_(Number), s_(std::to_string(v)) {}
    Json(unsigned v) : t_(Number), s_(std::to_string(v)) {}
    Json(unsigned long v) : t_(Number), s_(std::to_string(v)) {}
    Json(unsigned long long v) : t_(Number), s_(std::to_string(v)) {}
    Json(double v);
    Json(const char* s) : t_(String), s_(s) {}
    Json(std::string s) : t_(String), s_(std::move(s)) {}

    static Json array() { Json j; j.t_ = Array; return j; }
    static Json object() { Json j; j.t_ = Object; return j; }
    static Json number_text(std::string text) { Json j; j.t_ = Number; j.s_ = std::move(text); return j; }

    Type type() const { return t_; }
    bool is_null() const { return t_ == Null; }
    bool is_bool() const { return t_ == Bool; }
    bool is_number() const { return t_ == Number; }
    bool is_string() const { return t_ == String; }
    bool is_array() const { return t_ == Array; }
    bool is_object() const { return t_ == Object; }

    bool as_bool() const;
    long long as_int() const;
    unsigned long long as_uint() const;
    double as_double() const;
    const std::string& as_string() const;
    const std::string& number_text() const { return s_; }
    bool truthy() const;

    size_t size() const { return t_ == Array ? arr_.size() : t_ == Object ? obj_.size() : 0; }
    const Json& operator[](size_t i) const { return arr_.at(i); }
    Json& operator[](size_t i) { return arr_.at(i); }
    void push(Json v);
    std::vector<Json>& items() { return arr_; }
    const std::vector<Json>& items() const { return arr_; }

    bool has(const std::string& k) const;
    const Json& at(const std::string& k) const;
    const Json* find(const std::string& k) const;
    Json& operator[](const std::string& k);
    const Json& get(const std::string& k) const;
    std::string get_str(const std::string& k, const std::string& def = "") const;
    long long get_int(const std::string& k, long long def = 0) const;
    bool get_bool(const std::string& k, bool def = false) const;
    std::vector<std::pair<std::string, Json>>& members() { return obj_; }
    const std::vector<std::pair<std::string, Json>>& members() const { return obj_; }
    void erase(const std::string& k);

    std::string dump(int indent = -1) const;
    static Json parse(const std::string& text);

private:
    void dump_to(std::string& out, int indent, int level) const;
    Type t_ = Null;
    bool b_ = false;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::pair<std::string, Json>> obj_;
};

std::string json_quote(const std::string& s);

}
