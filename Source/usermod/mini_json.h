// ============================================================================
// mini_json.h — 极简 JSON 解析（只为读 Faust 产出的元数据 JSON）
//
// 为什么自己写：
//   · 不想给 POC 引入第三方依赖（nlohmann 单头 ~25k 行，编译时间不划算）
//   · 需要的只是「读几个字段 + 递归走 ui 数组」，不需要序列化/修改
//   · Faust 的 JSON 是机器生成的，格式规整（无注释、无尾逗号）
//
// 支持：null / true / false / 数字 / 字符串（含 \" \\ \/ \b \f \n \r \t \uXXXX）
//       / 数组 / 对象。不支持：注释、尾随逗号、NaN/Infinity 字面量。
// ============================================================================

#pragma once

#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace minijson {

struct Value {
  enum Kind { kNull, kBool, kNum, kStr, kArr, kObj };

  Kind        kind = kNull;
  bool        boolean = false;
  double      number = 0.0;
  std::string string;

  // 用 unique_ptr 承载子节点：避免「容器内嵌不完整类型」的移植性顾虑，
  // 也避免深拷贝整棵 JSON 树（Faust 的 ui 数组可以很深）。
  std::vector<std::unique_ptr<Value>> items;                                  // 数组
  std::vector<std::pair<std::string, std::unique_ptr<Value>>> fields;         // 对象

  bool isNull() const { return kind == kNull; }
  bool isBool() const { return kind == kBool; }
  bool isNum()  const { return kind == kNum;  }
  bool isStr()  const { return kind == kStr;  }
  bool isArr()  const { return kind == kArr;  }
  bool isObj()  const { return kind == kObj;  }

  // ---- 只读访问 ----
  const Value* find(const std::string& key) const {
    if (kind != kObj) return nullptr;
    for (const auto& kv : fields)
      if (kv.first == key) return kv.second.get();
    return nullptr;
  }

  std::string strOr(const std::string& key, const std::string& def) const {
    const Value* v = find(key);
    return (v && v->isStr()) ? v->string : def;
  }

  double numOr(const std::string& key, double def) const {
    const Value* v = find(key);
    return (v && v->isNum()) ? v->number : def;
  }

  int intOr(const std::string& key, int def) const {
    const Value* v = find(key);
    return (v && v->isNum()) ? static_cast<int>(v->number) : def;
  }

  bool boolOr(const std::string& key, bool def) const {
    const Value* v = find(key);
    return (v && v->isBool()) ? v->boolean : def;
  }
};

namespace detail {

struct Parser {
  const char* begin = nullptr;
  const char* p = nullptr;
  const char* end = nullptr;
  std::string err;

  bool fail(const std::string& what) {
    if (err.empty()) err = what + " (offset " + std::to_string(p - begin) + ")";
    return false;
  }

  void skipWs() {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
  }

  bool parseValue(Value& out);

  bool expect(char c) {
    skipWs();
    if (p >= end || *p != c) { err = std::string("expect '") + c + "'"; return false; }
    ++p;
    return true;
  }

  bool parseString(std::string& out) {
    if (!expect('"')) return false;
    out.clear();
    while (p < end) {
      char c = *p++;
      if (c == '"') return true;
      if (c != '\\') { out.push_back(c); continue; }
      if (p >= end) break;
      char e = *p++;
      switch (e) {
        case '"':  out.push_back('"');  break;
        case '\\': out.push_back('\\'); break;
        case '/':  out.push_back('/');  break;
        case 'b':  out.push_back('\b'); break;
        case 'f':  out.push_back('\f'); break;
        case 'n':  out.push_back('\n'); break;
        case 'r':  out.push_back('\r'); break;
        case 't':  out.push_back('\t'); break;
        case 'u': {
          if (end - p < 4) return fail("bad \\u escape");
          unsigned cp = 0;
          for (int i = 0; i < 4; ++i) {
            char h = *p++;
            cp <<= 4;
            if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
            else return fail("bad hex in \\u");
          }
          // 只处理 BMP：非 BMP 走代理对时退化为 '?'（Faust 元数据里基本不会出现）
          if (cp < 0x80) {
            out.push_back((char) cp);
          } else if (cp < 0x800) {
            out.push_back((char) (0xC0 | (cp >> 6)));
            out.push_back((char) (0x80 | (cp & 0x3F)));
          } else if (cp < 0x10000) {
            out.push_back((char) (0xE0 | (cp >> 12)));
            out.push_back((char) (0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char) (0x80 | (cp & 0x3F)));
          } else {
            out.push_back('?');
          }
          break;
        }
        default: return fail("bad escape");
      }
    }
    return fail("unterminated string");
  }

  bool parseNumber(Value& out) {
    const char* start = p;
    if (p < end && (*p == '-' || *p == '+')) ++p;
    bool any = false;
    while (p < end && (*p >= '0' && *p <= '9')) { ++p; any = true; }
    if (p < end && *p == '.') { ++p; while (p < end && (*p >= '0' && *p <= '9')) { ++p; any = true; } }
    if (any && p < end && (*p == 'e' || *p == 'E')) {
      ++p;
      if (p < end && (*p == '-' || *p == '+')) ++p;
      while (p < end && (*p >= '0' && *p <= '9')) ++p;
    }
    if (!any) return fail("bad number");
    out.kind = Value::kNum;
    out.number = std::strtod(std::string(start, p).c_str(), nullptr);
    return true;
  }
};

inline bool Parser::parseValue(Value& out) {
  skipWs();
  if (p >= end) return fail("unexpected end");

  const char c = *p;
  if (c == '{') {
    ++p;
    out.kind = Value::kObj;
    skipWs();
    if (p < end && *p == '}') { ++p; return true; }
    while (true) {
      skipWs();
      std::string key;
      if (!parseString(key)) return false;
      if (!expect(':')) return false;
      auto child = std::make_unique<Value>();
      if (!parseValue(*child)) return false;
      out.fields.emplace_back(std::move(key), std::move(child));
      skipWs();
      if (p < end && *p == ',') { ++p; continue; }
      if (p < end && *p == '}') { ++p; return true; }
      return fail("expect ',' or '}'");
    }
  }

  if (c == '[') {
    ++p;
    out.kind = Value::kArr;
    skipWs();
    if (p < end && *p == ']') { ++p; return true; }
    while (true) {
      auto child = std::make_unique<Value>();
      if (!parseValue(*child)) return false;
      out.items.push_back(std::move(child));
      skipWs();
      if (p < end && *p == ',') { ++p; continue; }
      if (p < end && *p == ']') { ++p; return true; }
      return fail("expect ',' or ']'");
    }
  }

  if (c == '"') { out.kind = Value::kStr; return parseString(out.string); }

  if (end - p >= 4 && std::string(p, p + 4) == "true")  { p += 4; out.kind = Value::kBool; out.boolean = true;  return true; }
  if (end - p >= 5 && std::string(p, p + 5) == "false") { p += 5; out.kind = Value::kBool; out.boolean = false; return true; }
  if (end - p >= 4 && std::string(p, p + 4) == "null")  { p += 4; out.kind = Value::kNull; return true; }

  return parseNumber(out);
}

}  // namespace detail

// 解析整段文本。失败时 error 里带原因；成功时 root 被填充。
inline bool parse(const std::string& text, Value& root, std::string* error) {
  detail::Parser ps;
  ps.begin = text.data();
  ps.p     = text.data();
  ps.end   = text.data() + text.size();
  if (!ps.parseValue(root)) {
    if (error) *error = ps.err.empty() ? std::string("JSON 解析失败") : ps.err;
    return false;
  }
  return true;
}

}  // namespace minijson
