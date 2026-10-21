#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Small JSON subset for snapshots and i3 payloads. Not a plugin API.
struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    std::string text;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string, JsonValue>> object;

    const JsonValue *find(const std::string &key) const;
    bool as_bool(bool fallback) const;
    int as_int(int fallback) const;
};

bool json_parse(const std::string &input, JsonValue *value);

std::string json_escape(const std::string &value);

// Compact writer. Objects and arrays only, in the order keys are added.
class JsonWriter {
public:
    void begin_object();
    void end_object();
    void begin_array();
    void end_array();
    void key(const std::string &name);
    void string(const std::string &value);
    void integer(long long value);
    void boolean(bool value);
    void null();
    std::string str() const;

private:
    struct Frame {
        bool first = true;
    };

    void before_value();

    std::string out_;
    std::vector<Frame> stack_;
    bool after_key_ = false;
};

std::string json_unavailable(const char *source, std::uint64_t seq, const char *reason);
