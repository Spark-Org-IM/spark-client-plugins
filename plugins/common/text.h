#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace spark::plugin_common {

// Text helpers shared by the official extensions. An extension must not link
// against spark_core, so this header carries its own copies instead of
// reaching into the host's private symbols. It is header-only: every module
// keeps its own inline copy.

// Decodes one UTF-8 code point at `i`. Returns the number of bytes consumed,
// or 0 at the end of the string.
inline std::size_t Utf8Decode(const std::string& s, std::size_t i,
                              char32_t& cp) {
  if (i >= s.size()) return 0;
  const unsigned char c = static_cast<unsigned char>(s[i]);
  if (c < 0x80) {
    cp = c;
    return 1;
  }
  std::size_t length = 0;
  char32_t value = 0;
  if ((c & 0xE0) == 0xC0) {
    length = 2;
    value = c & 0x1F;
  } else if ((c & 0xF0) == 0xE0) {
    length = 3;
    value = c & 0x0F;
  } else if ((c & 0xF8) == 0xF0) {
    length = 4;
    value = c & 0x07;
  } else {
    cp = 0xFFFD;
    return 1;
  }
  if (i + length > s.size()) {
    cp = 0xFFFD;
    return 1;
  }
  for (std::size_t k = 1; k < length; ++k) {
    const unsigned char next = static_cast<unsigned char>(s[i + k]);
    if ((next & 0xC0) != 0x80) {
      cp = 0xFFFD;
      return k;
    }
    value = (value << 6) | (next & 0x3F);
  }
  cp = value;
  return length;
}

// Terminal columns occupied by one code point (0, 1 or 2).
inline std::size_t CodePointWidth(char32_t cp) {
  if (cp == 0) return 0;
  if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return 0;
  if (cp >= 0x1100 &&
      (cp <= 0x115F || cp == 0x2329 || cp == 0x232A ||
       (cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) ||
       (cp >= 0xAC00 && cp <= 0xD7A3) ||
       (cp >= 0xF900 && cp <= 0xFAFF) ||
       (cp >= 0xFE30 && cp <= 0xFE6F) ||
       (cp >= 0xFF00 && cp <= 0xFF60) ||
       (cp >= 0xFFE0 && cp <= 0xFFE6) ||
       (cp >= 0x1F300 && cp <= 0x1FAFF))) {
    return 2;
  }
  return 1;
}

inline int DisplayWidth(const std::string& text) {
  int width = 0;
  for (std::size_t i = 0; i < text.size();) {
    char32_t cp = 0;
    const std::size_t n = Utf8Decode(text, i, cp);
    if (n == 0) break;
    width += static_cast<int>(CodePointWidth(cp));
    i += n;
  }
  return width;
}

// Hard-wraps on width, keeping existing newlines.
inline std::vector<std::string> WrapText(const std::string& text,
                                         std::size_t width) {
  if (width < 1) width = 1;
  std::vector<std::string> out;
  std::string line;
  std::size_t line_width = 0;
  for (std::size_t i = 0; i < text.size();) {
    if (text[i] == '\n') {
      out.push_back(line);
      line.clear();
      line_width = 0;
      ++i;
      continue;
    }
    char32_t cp = 0;
    const std::size_t n = Utf8Decode(text, i, cp);
    const std::size_t w = CodePointWidth(cp);
    if (line_width + w > width && !line.empty()) {
      out.push_back(line);
      line.clear();
      line_width = 0;
    }
    line.append(text, i, n);
    line_width += w;
    i += n;
  }
  out.push_back(line);
  return out;
}

inline std::string Trim(const std::string& s) {
  const auto begin = s.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return {};
  const auto end = s.find_last_not_of(" \t\r\n");
  return s.substr(begin, end - begin + 1);
}

inline std::string ToLower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

inline std::string Tr(const std::string& zh, const std::string& en,
                      const std::string& lang) {
  return ToLower(Trim(lang)).rfind("en", 0) == 0 ? en : zh;
}

}  // namespace spark::plugin_common
