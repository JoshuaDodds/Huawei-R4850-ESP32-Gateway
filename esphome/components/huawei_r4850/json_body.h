// Minimal parser for flat JSON request bodies: {"key": number | true | false, ...}.
// Pure C++ (host-tested). Anything else (nesting, strings as values, duplicates, trailing junk)
// is refused, so a malformed request never turns into a command.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace r4850 {

class FlatJson {
 public:
  static constexpr size_t MAX_KEYS = 6;
  enum class Type : uint8_t { NUMBER, BOOL };

  // False if the body is not a flat object of numbers / booleans.
  bool parse(const std::string &s) {
    n_ = 0;
    size_t i = 0;
    ws_(s, i);
    if (i >= s.size() || s[i] != '{')
      return false;
    i++;
    ws_(s, i);
    if (i < s.size() && s[i] == '}') {
      i++;
      ws_(s, i);
      return i == s.size();
    }
    while (true) {
      if (n_ >= MAX_KEYS)
        return false;
      ws_(s, i);
      if (i >= s.size() || s[i] != '"')
        return false;
      const size_t ks = ++i;
      while (i < s.size() && s[i] != '"') {
        const char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
          return false;
        i++;
      }
      if (i >= s.size() || i == ks || i - ks >= sizeof(Entry::key))
        return false;
      Entry &e = e_[n_];
      std::memcpy(e.key, s.data() + ks, i - ks);
      e.key[i - ks] = '\0';
      for (size_t k = 0; k < n_; k++)
        if (std::strcmp(e_[k].key, e.key) == 0)
          return false;  // duplicate key
      i++;
      ws_(s, i);
      if (i >= s.size() || s[i] != ':')
        return false;
      i++;
      ws_(s, i);
      if (s.compare(i, 4, "true") == 0) {
        e.type = Type::BOOL;
        e.b = true;
        i += 4;
      } else if (s.compare(i, 5, "false") == 0) {
        e.type = Type::BOOL;
        e.b = false;
        i += 5;
      } else {
        // JSON number: -?digits[.digits][e[+-]digits]
        const size_t ns = i;
        if (i < s.size() && s[i] == '-')
          i++;
        size_t d = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
          i++;
        if (i == d)
          return false;
        if (i < s.size() && s[i] == '.') {
          i++;
          d = i;
          while (i < s.size() && s[i] >= '0' && s[i] <= '9')
            i++;
          if (i == d)
            return false;
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
          i++;
          if (i < s.size() && (s[i] == '+' || s[i] == '-'))
            i++;
          d = i;
          while (i < s.size() && s[i] >= '0' && s[i] <= '9')
            i++;
          if (i == d)
            return false;
        }
        if (i - ns > 31)
          return false;
        char buf[32];
        std::memcpy(buf, s.data() + ns, i - ns);
        buf[i - ns] = '\0';
        e.type = Type::NUMBER;
        e.d = std::strtod(buf, nullptr);
        if (!std::isfinite(e.d))
          return false;
      }
      n_++;
      ws_(s, i);
      if (i < s.size() && s[i] == ',') {
        i++;
        continue;
      }
      if (i < s.size() && s[i] == '}') {
        i++;
        ws_(s, i);
        return i == s.size();
      }
      return false;
    }
  }

  size_t size() const { return n_; }
  bool has(const char *k) const { return find_(k) != nullptr; }
  bool number(const char *k, double *out) const {
    const Entry *e = find_(k);
    if (e == nullptr || e->type != Type::NUMBER)
      return false;
    *out = e->d;
    return true;
  }
  bool is_true(const char *k) const {
    const Entry *e = find_(k);
    return e != nullptr && e->type == Type::BOOL && e->b;
  }
  // True if every key is one of `allowed` (nullptr-terminated).
  bool only(const char *const *allowed) const {
    for (size_t i = 0; i < n_; i++) {
      bool ok = false;
      for (const char *const *a = allowed; *a != nullptr; a++)
        if (std::strcmp(*a, e_[i].key) == 0)
          ok = true;
      if (!ok)
        return false;
    }
    return true;
  }

 private:
  struct Entry {
    char key[24]{};
    Type type{Type::NUMBER};
    double d{0};
    bool b{false};
  };
  static void ws_(const std::string &s, size_t &i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
      i++;
  }
  const Entry *find_(const char *k) const {
    for (size_t i = 0; i < n_; i++)
      if (std::strcmp(e_[i].key, k) == 0)
        return &e_[i];
    return nullptr;
  }
  Entry e_[MAX_KEYS]{};
  size_t n_{0};
};

// Host header check for POST requests (there is no login). Allowed: no Host, an IPv4 or [IPv6]
// literal, a ".local" name, or a name without a dot, each with an optional port. Anything else
// (a public domain) is refused: a DNS-rebinding page uses its own domain, which passes the
// origin check.
inline bool host_allowed(const std::string &host) {
  if (host.empty() || host[0] == '[')
    return true;
  std::string h = host.substr(0, host.find(':'));
  for (char &c : h)
    if (c >= 'A' && c <= 'Z')
      c = char(c - 'A' + 'a');
  if (!h.empty() && h.back() == '.')
    h.pop_back();
  if (h.empty())
    return false;
  bool ipv4 = true;
  for (char c : h)
    if (!((c >= '0' && c <= '9') || c == '.'))
      ipv4 = false;
  if (ipv4 || h.find('.') == std::string::npos)
    return true;
  return h.size() > 6 && h.compare(h.size() - 6, 6, ".local") == 0;
}

}  // namespace r4850
