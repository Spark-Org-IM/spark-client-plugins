#pragma once

#include <cstddef>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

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

inline std::vector<std::string> SplitLines(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) out.push_back(line);
  if (!text.empty() && text.back() == '\n') out.emplace_back();
  return out;
}

// Collapses repeated blank lines and trims every line.
inline std::string NormalizePlainText(const std::string& input) {
  const std::vector<std::string> lines = SplitLines(input);
  std::string out;
  bool pending_blank = false;
  for (const std::string& line : lines) {
    const std::string trimmed = Trim(line);
    if (trimmed.empty()) {
      if (!out.empty()) pending_blank = true;
      continue;
    }
    if (!out.empty()) out += pending_blank ? "\n\n" : "\n";
    out += trimmed;
    pending_blank = false;
  }
  return out;
}

inline std::string DecodeHtmlEntities(const std::string& input) {
  static const std::pair<const char*, const char*> kEntities[] = {
      {"&amp;", "&"},   {"&lt;", "<"},    {"&gt;", ">"},
      {"&quot;", "\""}, {"&#39;", "'"},   {"&#x27;", "'"},
      {"&apos;", "'"},  {"&nbsp;", " "},  {"&mdash;", "\xE2\x80\x94"},
      {"&ndash;", "\xE2\x80\x93"},      {"&hellip;", "\xE2\x80\xA6"},
  };
  std::string out = input;
  for (const auto& [from, to] : kEntities) {
    const std::size_t from_len = std::char_traits<char>::length(from);
    const std::size_t to_len = std::char_traits<char>::length(to);
    std::size_t position = 0;
    while ((position = out.find(from, position)) != std::string::npos) {
      out.replace(position, from_len, to);
      position += to_len;
    }
  }
  return out;
}

// Collapses HTML block tags into blank-line separated plain text.
inline std::string StripHtml(const std::string& html) {
  std::string stripped;
  stripped.reserve(html.size());
  for (std::size_t i = 0; i < html.size();) {
    if (html[i] != '<') {
      stripped.push_back(html[i++]);
      continue;
    }
    const std::size_t end = html.find('>', i);
    if (end == std::string::npos) {
      stripped.append(html, i, std::string::npos);
      break;
    }
    std::string tag = ToLower(Trim(html.substr(i + 1, end - i - 1)));
    if (!tag.empty() && tag.front() == '/') tag.erase(0, 1);
    const std::size_t attributes = tag.find_first_of(" \t\r\n/");
    if (attributes != std::string::npos) tag.erase(attributes);
    if (tag == "br" || tag == "p" || tag == "div" || tag == "li" ||
        tag == "tr" || tag == "blockquote" || tag == "pre" || tag == "h1" ||
        tag == "h2" || tag == "h3" || tag == "h4" || tag == "h5" ||
        tag == "h6") {
      stripped.push_back('\n');
    }
    i = end + 1;
  }
  return NormalizePlainText(DecodeHtmlEntities(stripped));
}

// Truncates an ISO date by accuracy: year -> 2026, day -> 2026-11-29.
inline std::string FormatDate(const std::string& start,
                              const std::string& accuracy) {
  std::string value = Trim(start);
  if (value.empty()) return value;
  if (value.size() > 10 && value[10] == 'T') value[10] = ' ';
  std::size_t length = value.size();
  const std::string unit = ToLower(Trim(accuracy));
  if (unit == "year") {
    length = 4;
  } else if (unit == "month") {
    length = 7;
  } else if (unit == "day") {
    length = 10;
  } else if (unit == "hour") {
    length = 13;
  } else if (unit == "minute") {
    length = 16;
  } else if (unit == "second") {
    length = 19;
  }
  if (length < value.size()) value.resize(length);
  return value;
}

// Formats the API `date` field: a string or {"start","accuracy"}.
inline std::string FormatDateField(const nlohmann::json& object) {
  if (!object.is_object() || !object.contains("date")) return {};
  const nlohmann::json& date = object.at("date");
  if (date.is_string()) return date.get<std::string>();
  if (date.is_object()) {
    return FormatDate(date.value("start", std::string{}),
                      date.value("accuracy", std::string{}));
  }
  return {};
}

}  // namespace spark::plugin_common
