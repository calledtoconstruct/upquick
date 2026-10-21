#include "data/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

class Parser {
public:
    explicit Parser(const std::string &input)
        : input_(input)
    {
    }

    bool parse(JsonValue *value)
    {
        if (!parse_value(value))
            return false;
        skip();
        return index_ == input_.size();
    }

private:
    void skip()
    {
        while (index_ < input_.size()) {
            const unsigned char c = static_cast<unsigned char>(input_[index_]);
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                break;
            ++index_;
        }
    }

    bool parse_value(JsonValue *value)
    {
        skip();
        if (index_ >= input_.size() || value == nullptr)
            return false;
        const char c = input_[index_];
        if (c == '{')
            return parse_object(value);
        if (c == '[')
            return parse_array(value);
        if (c == '"') {
            value->type = JsonValue::Type::String;
            return parse_string(&value->text);
        }
        if (c == 't' || c == 'f')
            return parse_bool(value);
        if (c == 'n')
            return parse_null(value);
        if (c == '-' || (c >= '0' && c <= '9'))
            return parse_number(value);
        return false;
    }

    bool parse_object(JsonValue *value)
    {
        if (!consume('{'))
            return false;
        value->type = JsonValue::Type::Object;
        value->object.clear();
        skip();
        if (consume('}'))
            return true;
        while (index_ < input_.size()) {
            std::string key;
            if (!parse_string(&key) || !consume(':'))
                return false;
            JsonValue child;
            if (!parse_value(&child))
                return false;
            value->object.emplace_back(std::move(key), std::move(child));
            skip();
            if (consume('}'))
                return true;
            if (!consume(','))
                return false;
        }
        return false;
    }

    bool parse_array(JsonValue *value)
    {
        if (!consume('['))
            return false;
        value->type = JsonValue::Type::Array;
        value->array.clear();
        skip();
        if (consume(']'))
            return true;
        while (index_ < input_.size()) {
            JsonValue child;
            if (!parse_value(&child))
                return false;
            value->array.push_back(std::move(child));
            skip();
            if (consume(']'))
                return true;
            if (!consume(','))
                return false;
        }
        return false;
    }

    bool parse_string(std::string *text)
    {
        if (!consume('"') || text == nullptr)
            return false;
        text->clear();
        while (index_ < input_.size()) {
            const unsigned char c = static_cast<unsigned char>(input_[index_++]);
            if (c == '"')
                return true;
            if (c == '\\') {
                if (index_ >= input_.size())
                    return false;
                const char esc = input_[index_++];
                if (esc == '"' || esc == '\\' || esc == '/') {
                    text->push_back(esc);
                } else if (esc == 'b') {
                    text->push_back('\b');
                } else if (esc == 'f') {
                    text->push_back('\f');
                } else if (esc == 'n') {
                    text->push_back('\n');
                } else if (esc == 'r') {
                    text->push_back('\r');
                } else if (esc == 't') {
                    text->push_back('\t');
                } else if (esc == 'u') {
                    int codepoint = 0;
                    if (!parse_hex4(&codepoint) || !append_utf8(text, codepoint))
                        return false;
                } else {
                    return false;
                }
            } else if (c < 0x20) {
                return false;
            } else {
                text->push_back(static_cast<char>(c));
            }
        }
        return false;
    }

    bool parse_hex4(int *codepoint)
    {
        int value = 0;
        for (int i = 0; i < 4; ++i) {
            if (index_ >= input_.size())
                return false;
            const char c = input_[index_++];
            int digit = -1;
            if (c >= '0' && c <= '9')
                digit = c - '0';
            else if (c >= 'a' && c <= 'f')
                digit = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F')
                digit = c - 'A' + 10;
            if (digit < 0)
                return false;
            value = value * 16 + digit;
        }
        *codepoint = value;
        return true;
    }

    bool append_utf8(std::string *text, int codepoint)
    {
        if (codepoint <= 0 || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF))
            return false;
        if (codepoint < 0x80) {
            text->push_back(static_cast<char>(codepoint));
        } else if (codepoint < 0x800) {
            text->push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
            text->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else if (codepoint < 0x10000) {
            text->push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
            text->push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            text->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else {
            text->push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
            text->push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
            text->push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            text->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
        return true;
    }

    bool parse_bool(JsonValue *value)
    {
        if (match("true")) {
            value->type = JsonValue::Type::Bool;
            value->boolean = true;
            return true;
        }
        if (match("false")) {
            value->type = JsonValue::Type::Bool;
            value->boolean = false;
            return true;
        }
        return false;
    }

    bool parse_null(JsonValue *value)
    {
        if (!match("null"))
            return false;
        value->type = JsonValue::Type::Null;
        return true;
    }

    bool parse_number(JsonValue *value)
    {
        const char *start = input_.c_str() + index_;
        char *end = nullptr;
        const double number = std::strtod(start, &end);
        if (end == start || !std::isfinite(number))
            return false;
        index_ = static_cast<std::size_t>(end - input_.c_str());
        value->type = JsonValue::Type::Number;
        value->number = number;
        return true;
    }

    bool consume(char expected)
    {
        skip();
        if (index_ >= input_.size() || input_[index_] != expected)
            return false;
        ++index_;
        return true;
    }

    bool match(const char *literal)
    {
        const std::size_t length = std::char_traits<char>::length(literal);
        if (index_ + length > input_.size() || input_.compare(index_, length, literal) != 0)
            return false;
        index_ += length;
        return true;
    }

    const std::string &input_;
    std::size_t index_ = 0;
};

} // namespace

const JsonValue *JsonValue::find(const std::string &key) const
{
    if (type != Type::Object)
        return nullptr;
    for (const auto &entry : object) {
        if (entry.first == key)
            return &entry.second;
    }
    return nullptr;
}

bool JsonValue::as_bool(bool fallback) const
{
    if (type != Type::Bool)
        return fallback;
    return boolean;
}

int JsonValue::as_int(int fallback) const
{
    if (type != Type::Number || !std::isfinite(number))
        return fallback;
    return static_cast<int>(number);
}

bool json_parse(const std::string &input, JsonValue *value)
{
    if (value == nullptr)
        return false;
    *value = JsonValue();
    Parser parser(input);
    return parser.parse(value);
}

std::string json_escape(const std::string &value)
{
    std::string out;
    out.reserve(value.size());
    for (unsigned char c : value) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

void JsonWriter::before_value()
{
    if (after_key_) {
        after_key_ = false;
        return;
    }
    if (stack_.empty())
        return;
    if (!stack_.back().first)
        out_.push_back(',');
    stack_.back().first = false;
}

void JsonWriter::begin_object()
{
    before_value();
    out_.push_back('{');
    stack_.push_back(Frame{});
}

void JsonWriter::end_object()
{
    if (!stack_.empty())
        stack_.pop_back();
    out_.push_back('}');
    after_key_ = false;
}

void JsonWriter::begin_array()
{
    before_value();
    out_.push_back('[');
    stack_.push_back(Frame{});
}

void JsonWriter::end_array()
{
    if (!stack_.empty())
        stack_.pop_back();
    out_.push_back(']');
    after_key_ = false;
}

void JsonWriter::key(const std::string &name)
{
    before_value();
    out_.push_back('"');
    out_ += json_escape(name);
    out_ += "\":";
    after_key_ = true;
}

void JsonWriter::string(const std::string &value)
{
    before_value();
    out_.push_back('"');
    out_ += json_escape(value);
    out_.push_back('"');
}

void JsonWriter::integer(long long value)
{
    before_value();
    char buf[32];
    std::snprintf(buf, sizeof buf, "%lld", value);
    out_ += buf;
}

void JsonWriter::boolean(bool value)
{
    before_value();
    out_ += value ? "true" : "false";
}

void JsonWriter::null()
{
    before_value();
    out_ += "null";
}

std::string JsonWriter::str() const
{
    return out_;
}

std::string json_unavailable(const char *source, std::uint64_t seq, const char *reason)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string(source == nullptr ? "" : source);
    writer.key("seq");
    writer.integer(static_cast<long long>(seq));
    writer.key("available");
    writer.boolean(false);
    writer.key("reason");
    writer.string(reason == nullptr ? "" : reason);
    writer.end_object();
    return writer.str();
}
