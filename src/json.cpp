#include "json.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "common.h"

namespace gc {

const JsonValue* JsonValue::get(const std::string& key) const {
  if (type != Type::Object) return nullptr;
  for (const auto& kv : obj)
    if (kv.first == key) return &kv.second;
  return nullptr;
}

std::string JsonValue::get_str(const std::string& key, const std::string& def) const {
  const JsonValue* v = get(key);
  return v && v->type == Type::String ? v->s : def;
}

double JsonValue::get_num(const std::string& key, double def) const {
  const JsonValue* v = get(key);
  return v && v->type == Type::Number ? v->n : def;
}

bool JsonValue::get_bool(const std::string& key, bool def) const {
  const JsonValue* v = get(key);
  return v && v->type == Type::Bool ? v->b : def;
}

namespace {

constexpr int kMaxDepth = 64;

class Parser {
 public:
  explicit Parser(const std::string& t) : t_(t) {}

  bool document(JsonValue& out, std::string& err) {
    if (t_.size() >= 3 && (unsigned char)t_[0] == 0xEF && (unsigned char)t_[1] == 0xBB && (unsigned char)t_[2] == 0xBF)
      i_ = 3;  // UTF-8 byte-order mark (Notepad adds one)
    ws();
    if (!value(out, 0)) {
      err = error_ + fmt(" at byte %zu", i_);
      return false;
    }
    ws();
    if (i_ != t_.size()) {
      err = fmt("unexpected text after the JSON value at byte %zu", i_);
      return false;
    }
    return true;
  }

 private:
  bool fail(const char* msg) {
    if (error_.empty()) error_ = msg;
    return false;
  }
  void ws() {
    while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\t' || t_[i_] == '\n' || t_[i_] == '\r')) ++i_;
  }
  bool lit(const char* word) {
    size_t n = std::strlen(word);
    if (t_.compare(i_, n, word) != 0) return fail("invalid literal");
    i_ += n;
    return true;
  }

  bool value(JsonValue& v, int depth) {
    if (depth > kMaxDepth) return fail("nested too deeply");
    if (i_ >= t_.size()) return fail("unexpected end of input");
    char c = t_[i_];
    if (c == '{') return object(v, depth);
    if (c == '[') return array(v, depth);
    if (c == '"') {
      v.type = JsonValue::Type::String;
      return string(v.s);
    }
    if (c == 't') {
      v.type = JsonValue::Type::Bool;
      v.b = true;
      return lit("true");
    }
    if (c == 'f') {
      v.type = JsonValue::Type::Bool;
      v.b = false;
      return lit("false");
    }
    if (c == 'n') {
      v.type = JsonValue::Type::Null;
      return lit("null");
    }
    if (c == '-' || (c >= '0' && c <= '9')) return number(v);
    return fail("unexpected character");
  }

  bool object(JsonValue& v, int depth) {
    v.type = JsonValue::Type::Object;
    ++i_;  // {
    ws();
    if (i_ < t_.size() && t_[i_] == '}') {
      ++i_;
      return true;
    }
    while (true) {
      ws();
      if (i_ >= t_.size() || t_[i_] != '"') return fail("expected a key");
      std::string key;
      if (!string(key)) return false;
      ws();
      if (i_ >= t_.size() || t_[i_] != ':') return fail("expected ':'");
      ++i_;
      ws();
      v.obj.emplace_back(std::move(key), JsonValue());
      if (!value(v.obj.back().second, depth + 1)) return false;
      ws();
      if (i_ < t_.size() && t_[i_] == ',') {
        ++i_;
        continue;
      }
      if (i_ < t_.size() && t_[i_] == '}') {
        ++i_;
        return true;
      }
      return fail("expected ',' or '}'");
    }
  }

  bool array(JsonValue& v, int depth) {
    v.type = JsonValue::Type::Array;
    ++i_;  // [
    ws();
    if (i_ < t_.size() && t_[i_] == ']') {
      ++i_;
      return true;
    }
    while (true) {
      ws();
      v.arr.emplace_back();
      if (!value(v.arr.back(), depth + 1)) return false;
      ws();
      if (i_ < t_.size() && t_[i_] == ',') {
        ++i_;
        continue;
      }
      if (i_ < t_.size() && t_[i_] == ']') {
        ++i_;
        return true;
      }
      return fail("expected ',' or ']'");
    }
  }

  bool hex4(unsigned& out) {
    if (i_ + 4 > t_.size()) return fail("short \\u escape");
    out = 0;
    for (int k = 0; k < 4; ++k) {
      char c = t_[i_++];
      out <<= 4;
      if (c >= '0' && c <= '9') out |= (unsigned)(c - '0');
      else if (c >= 'a' && c <= 'f') out |= (unsigned)(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') out |= (unsigned)(c - 'A' + 10);
      else return fail("bad \\u escape");
    }
    return true;
  }

  static void utf8(std::string& s, unsigned cp) {
    if (cp < 0x80) {
      s += (char)cp;
    } else if (cp < 0x800) {
      s += (char)(0xC0 | (cp >> 6));
      s += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      s += (char)(0xE0 | (cp >> 12));
      s += (char)(0x80 | ((cp >> 6) & 0x3F));
      s += (char)(0x80 | (cp & 0x3F));
    } else {
      s += (char)(0xF0 | (cp >> 18));
      s += (char)(0x80 | ((cp >> 12) & 0x3F));
      s += (char)(0x80 | ((cp >> 6) & 0x3F));
      s += (char)(0x80 | (cp & 0x3F));
    }
  }

  bool string(std::string& out) {
    ++i_;  // opening quote
    while (true) {
      if (i_ >= t_.size()) return fail("unterminated string");
      char c = t_[i_++];
      if (c == '"') return true;
      if ((unsigned char)c < 0x20) return fail("control character in string");
      if (c != '\\') {
        out += c;
        continue;
      }
      if (i_ >= t_.size()) return fail("unterminated string");
      char e = t_[i_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          unsigned cp;
          if (!hex4(cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF && i_ + 1 < t_.size() && t_[i_] == '\\' && t_[i_ + 1] == 'u') {
            i_ += 2;
            unsigned lo;
            if (!hex4(lo)) return false;
            if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            else cp = 0xFFFD;
          } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;  // lone surrogate
          }
          utf8(out, cp);
          break;
        }
        default: return fail("bad escape");
      }
    }
  }

  bool number(JsonValue& v) {
    size_t start = i_;
    if (t_[i_] == '-') ++i_;
    auto digits = [&]() {
      size_t s = i_;
      while (i_ < t_.size() && t_[i_] >= '0' && t_[i_] <= '9') ++i_;
      return i_ > s;
    };
    if (!digits()) return fail("bad number");
    if (i_ < t_.size() && t_[i_] == '.') {
      ++i_;
      if (!digits()) return fail("bad number");
    }
    if (i_ < t_.size() && (t_[i_] == 'e' || t_[i_] == 'E')) {
      ++i_;
      if (i_ < t_.size() && (t_[i_] == '+' || t_[i_] == '-')) ++i_;
      if (!digits()) return fail("bad number");
    }
    std::string num = t_.substr(start, i_ - start);
    v.type = JsonValue::Type::Number;
    v.n = std::strtod(num.c_str(), nullptr);  // the report writes "C"-locale numbers
    if (!std::isfinite(v.n)) return fail("number out of range");
    return true;
  }

  const std::string& t_;
  size_t i_ = 0;
  std::string error_;
};

}  // namespace

bool json_parse(const std::string& text, JsonValue& out, std::string& err) {
  out = JsonValue();
  Parser p(text);
  return p.document(out, err);
}

}  // namespace gc
