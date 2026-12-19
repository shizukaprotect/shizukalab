// ShizukaProtect - minimal flat JSON (writer + flat-object parser) for the core engine.
#pragma once

#include <map>
#include <string>

namespace shz {

struct JValue {
    enum Kind { Null, Bool, Number, String } kind = Null;
    bool b = false;
    double num = 0;
    long long integer = 0;
    std::string str;
};

using JObject = std::map<std::string, JValue>;

bool parseFlatObject(const std::string& text, JObject& out);
std::string jsonString(const std::string& s);
std::string base64(const std::string& data);

class JsonWriter {
public:
    JsonWriter& key(const std::string& k);
    JsonWriter& str(const std::string& k, const std::string& v);
    JsonWriter& num(const std::string& k, long long v);
    JsonWriter& boolean(const std::string& k, bool v);
    JsonWriter& raw(const std::string& k, const std::string& json);
    std::string done() const { return "{" + body + "}"; }

private:
    std::string body;
};

inline std::string getStr(const JObject& o, const std::string& k, const std::string& def = "") {
    auto it = o.find(k);
    return it != o.end() && it->second.kind == JValue::String ? it->second.str : def;
}

inline long long getInt(const JObject& o, const std::string& k, long long def = 0) {
    auto it = o.find(k);
    return it != o.end() && it->second.kind == JValue::Number ? it->second.integer : def;
}

inline bool getBool(const JObject& o, const std::string& k, bool def) {
    auto it = o.find(k);
    if (it == o.end()) return def;
    if (it->second.kind == JValue::Bool) return it->second.b;
    if (it->second.kind == JValue::String) return it->second.str == "1" || it->second.str == "true";
    if (it->second.kind == JValue::Number) return it->second.integer != 0;
    return def;
}

}
