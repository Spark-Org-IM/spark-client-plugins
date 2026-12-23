#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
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

namespace text_detail {

inline void AppendUtf8(std::string& out, char32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

inline bool DecodeNamedHtmlEntity(const std::string& name, std::string& out) {
  static const std::pair<const char*, const char*> kEntities[] = {
      {"amp", "&"},       {"lt", "<"},        {"gt", ">"},
      {"quot", "\""},     {"apos", "'"},      {"nbsp", " "},
      {"mdash", "\xE2\x80\x94"}, {"ndash", "\xE2\x80\x93"},
      {"hellip", "\xE2\x80\xA6"}, {"copy", "\xC2\xA9"},
      {"reg", "\xC2\xAE"}, {"trade", "\xE2\x84\xA2"},
      {"laquo", "\xC2\xAB"}, {"raquo", "\xC2\xBB"},
      {"lsquo", "\xE2\x80\x98"}, {"rsquo", "\xE2\x80\x99"},
      {"ldquo", "\xE2\x80\x9C"}, {"rdquo", "\xE2\x80\x9D"},
      {"bull", "\xE2\x80\xA2"}, {"middot", "\xC2\xB7"},
      {"times", "\xC3\x97"}, {"divide", "\xC3\xB7"},
      {"deg", "\xC2\xB0"}, {"euro", "\xE2\x82\xAC"},
      {"pound", "\xC2\xA3"}, {"yen", "\xC2\xA5"},
      {"cent", "\xC2\xA2"}, {"sect", "\xC2\xA7"},
      {"para", "\xC2\xB6"}, {"plusmn", "\xC2\xB1"},
      {"frac12", "\xC2\xBD"}, {"frac14", "\xC2\xBC"},
      {"frac34", "\xC2\xBE"}, {"sup2", "\xC2\xB2"},
      {"sup3", "\xC2\xB3"}, {"micro", "\xC2\xB5"},
      {"ensp", " "}, {"emsp", " "}, {"thinsp", " "},
      {"shy", ""}, {"zwj", ""}, {"zwnj", ""},
  };
  const std::string lowered = ToLower(name);
  for (const auto& entry : kEntities) {
    if (lowered == entry.first) {
      out += entry.second;
      return true;
    }
  }
  return false;
}

inline bool DecodeNumericHtmlEntity(const std::string& name, std::string& out) {
  if (name.size() < 2 || name[0] != '#') return false;
  bool hex = false;
  std::size_t i = 1;
  if (name[i] == 'x' || name[i] == 'X') {
    hex = true;
    ++i;
  }
  if (i >= name.size()) return false;
  char32_t value = 0;
  for (; i < name.size(); ++i) {
    const char c = name[i];
    int digit = -1;
    if (c >= '0' && c <= '9') {
      digit = c - '0';
    } else if (hex && c >= 'a' && c <= 'f') {
      digit = c - 'a' + 10;
    } else if (hex && c >= 'A' && c <= 'F') {
      digit = c - 'A' + 10;
    }
    if (digit < 0 || value > 0x10FFFF) return false;
    value = value * (hex ? 16 : 10) + static_cast<char32_t>(digit);
  }
  if (value == 0 || value > 0x10FFFF ||
      (value >= 0xD800 && value <= 0xDFFF)) {
    return false;
  }
  AppendUtf8(out, value);
  return true;
}

inline std::string HtmlAttribute(const std::string& raw, std::size_t start,
                                 const char* wanted) {
  const std::string target = ToLower(wanted);
  std::size_t i = start;
  while (i < raw.size()) {
    while (i < raw.size() &&
           (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\r' ||
            raw[i] == '\n' || raw[i] == '/')) {
      ++i;
    }
    if (i >= raw.size()) break;
    const std::size_t name_begin = i;
    while (i < raw.size() && raw[i] != '=' && raw[i] != ' ' &&
           raw[i] != '\t' && raw[i] != '\r' && raw[i] != '\n' &&
           raw[i] != '/' && raw[i] != '>') {
      ++i;
    }
    const std::string name = ToLower(raw.substr(name_begin, i - name_begin));
    while (i < raw.size() &&
           (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\r' ||
            raw[i] == '\n')) {
      ++i;
    }
    std::string value;
    if (i < raw.size() && raw[i] == '=') {
      ++i;
      while (i < raw.size() &&
             (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\r' ||
              raw[i] == '\n')) {
        ++i;
      }
      if (i < raw.size() && (raw[i] == '"' || raw[i] == '\'')) {
        const char quote = raw[i++];
        const std::size_t value_begin = i;
        while (i < raw.size() && raw[i] != quote) ++i;
        value = raw.substr(value_begin, i - value_begin);
        if (i < raw.size()) ++i;
      } else {
        const std::size_t value_begin = i;
        while (i < raw.size() && raw[i] != ' ' && raw[i] != '\t' &&
               raw[i] != '\r' && raw[i] != '\n') {
          ++i;
        }
        value = raw.substr(value_begin, i - value_begin);
      }
    }
    if (!name.empty() && name == target) return value;
  }
  return {};
}

inline bool IsBlockTag(const std::string& tag) {
  return tag == "p" || tag == "div" || tag == "section" ||
         tag == "article" || tag == "header" || tag == "footer" ||
         tag == "li" || tag == "tr" || tag == "blockquote" ||
         tag == "pre" || tag == "h1" || tag == "h2" || tag == "h3" ||
         tag == "h4" || tag == "h5" || tag == "h6" || tag == "ul" ||
         tag == "ol" || tag == "hr";
}

inline bool IsLeapYear(int year) {
  return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

inline int DaysInMonth(int year, int month) {
  static const int kDays[] = {31, 28, 31, 30, 31, 30,
                              31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) return 0;
  if (month == 2 && IsLeapYear(year)) return 29;
  return kDays[month - 1];
}

// Days since 1970-01-01 in the proleptic Gregorian calendar.
inline long long DaysFromCivil(int year, unsigned month, unsigned day) {
  year -= month <= 2;
  const long long era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(year - era * 400);
  const unsigned doy =
      (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<long long>(doe) - 719468;
}

struct IsoFields {
  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  bool has_time = false;
  bool has_zone = false;
  bool iso_separator = false;
  long long utc_seconds = 0;
};

inline bool ParseFixedDigits(const std::string& text, std::size_t& pos,
                             std::size_t count, int& value) {
  if (pos + count > text.size()) return false;
  int result = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const char c = text[pos + i];
    if (c < '0' || c > '9') return false;
    result = result * 10 + (c - '0');
  }
  pos += count;
  value = result;
  return true;
}

inline bool ParseIsoFields(const std::string& input, IsoFields& out) {
  const std::string text = Trim(input);
  if (text.size() < 10) return false;
  std::size_t pos = 0;
  if (!ParseFixedDigits(text, pos, 4, out.year)) return false;
  if (pos >= text.size() || text[pos++] != '-') return false;
  if (!ParseFixedDigits(text, pos, 2, out.month)) return false;
  if (pos >= text.size() || text[pos++] != '-') return false;
  if (!ParseFixedDigits(text, pos, 2, out.day)) return false;
  if (out.month < 1 || out.month > 12 || out.day < 1 ||
      out.day > DaysInMonth(out.year, out.month)) {
    return false;
  }
  long long offset_minutes = 0;
  if (pos < text.size()) {
    const char separator = text[pos];
    if (separator != 'T' && separator != 't' && separator != ' ') {
      return false;
    }
    out.has_time = true;
    out.iso_separator = separator == 'T' || separator == 't';
    ++pos;
    if (!ParseFixedDigits(text, pos, 2, out.hour)) return false;
    if (pos >= text.size() || text[pos++] != ':') return false;
    if (!ParseFixedDigits(text, pos, 2, out.minute)) return false;
    if (pos < text.size() && text[pos] == ':') {
      ++pos;
      if (!ParseFixedDigits(text, pos, 2, out.second)) return false;
    }
    if (pos < text.size() && (text[pos] == '.' || text[pos] == ',')) {
      ++pos;
      const std::size_t fraction = pos;
      while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
        ++pos;
      }
      if (pos == fraction) return false;
    }
    if (pos < text.size()) {
      if (text[pos] == 'Z' || text[pos] == 'z') {
        out.has_zone = true;
        ++pos;
      } else if (text[pos] == '+' || text[pos] == '-') {
        const int sign = text[pos] == '-' ? -1 : 1;
        ++pos;
        int zone_hour = 0;
        int zone_minute = 0;
        if (!ParseFixedDigits(text, pos, 2, zone_hour)) return false;
        if (pos < text.size() && text[pos] == ':') ++pos;
        if (pos < text.size() &&
            !ParseFixedDigits(text, pos, 2, zone_minute)) {
          return false;
        }
        if (zone_hour > 23 || zone_minute > 59) return false;
        out.has_zone = true;
        offset_minutes =
            sign * (static_cast<long long>(zone_hour) * 60 + zone_minute);
      } else {
        return false;
      }
    }
    if (pos != text.size()) return false;
    if (out.hour > 23 || out.minute > 59 || out.second > 60) return false;
    if (out.second == 60) out.second = 59;
  }
  const long long days = DaysFromCivil(out.year,
                                       static_cast<unsigned>(out.month),
                                       static_cast<unsigned>(out.day));
  out.utc_seconds = days * 86400LL +
                    static_cast<long long>(out.hour) * 3600LL +
                    static_cast<long long>(out.minute) * 60LL +
                    static_cast<long long>(out.second) -
                    offset_minutes * 60LL;
  return true;
}

inline bool ToLocalTime(long long epoch, std::tm& out) {
  const std::time_t value = static_cast<std::time_t>(epoch);
  if (static_cast<long long>(value) != epoch) return false;
#if defined(_WIN32)
  return ::localtime_s(&out, &value) == 0;
#else
  return ::localtime_r(&value, &out) != nullptr;
#endif
}

inline std::string FormatFields(int year, int month, int day, int hour,
                                int minute, int second, bool has_time,
                                const std::string& accuracy) {
  char buffer[64];
  std::string unit = ToLower(Trim(accuracy));
  // A date without a time has no hour/minute/second to print, even when the
  // caller's accuracy asks for one.
  if (!has_time &&
      (unit == "hour" || unit == "minute" || unit == "second")) {
    unit = "day";
  }
  if (unit == "year") {
    std::snprintf(buffer, sizeof(buffer), "%04d", year);
  } else if (unit == "month") {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d", year, month);
  } else if (unit == "day") {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", year, month, day);
  } else if (unit == "hour") {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d", year, month,
                  day, hour);
  } else if (unit == "minute") {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d", year,
                  month, day, hour, minute);
  } else if (unit == "second") {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d",
                  year, month, day, hour, minute, second);
  } else if (has_time) {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d",
                  year, month, day, hour, minute, second);
  } else {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", year, month, day);
  }
  return buffer;
}

}  // namespace text_detail

inline std::string DecodeHtmlEntities(const std::string& input) {
  if (input.find('&') == std::string::npos) return input;
  std::string out;
  out.reserve(input.size());
  for (std::size_t i = 0; i < input.size();) {
    if (input[i] != '&') {
      out.push_back(input[i++]);
      continue;
    }
    const std::size_t semi = input.find(';', i + 1);
    if (semi == std::string::npos || semi - i > 32) {
      out.push_back(input[i++]);
      continue;
    }
    const std::string name = input.substr(i + 1, semi - i - 1);
    std::string decoded;
    if (text_detail::DecodeNumericHtmlEntity(name, decoded) ||
        text_detail::DecodeNamedHtmlEntity(name, decoded)) {
      out += decoded;
      i = semi + 1;
    } else {
      out.push_back(input[i++]);
    }
  }
  return out;
}

// Collapses HTML block tags into blank-line separated plain text. Links keep
// their target as Markdown, images keep their URL, and entities are decoded.
inline std::string StripHtml(const std::string& html) {
  std::string stripped;
  stripped.reserve(html.size());
  std::vector<std::pair<std::string, bool>> open_links;
  for (std::size_t i = 0; i < html.size();) {
    if (html[i] != '<') {
      stripped.push_back(html[i++]);
      continue;
    }
    if (html.compare(i, 4, "<!--") == 0) {
      const std::size_t comment_end = html.find("-->", i + 4);
      if (comment_end == std::string::npos) break;
      i = comment_end + 3;
      continue;
    }
    const std::size_t end = html.find('>', i + 1);
    if (end == std::string::npos) {
      stripped.append(html, i, std::string::npos);
      break;
    }
    std::string raw = Trim(html.substr(i + 1, end - i - 1));
    i = end + 1;
    if (raw.empty() || raw.front() == '!' || raw.front() == '?') continue;
    const bool closing = raw.front() == '/';
    if (closing) raw.erase(0, 1);
    std::size_t pos = 0;
    while (pos < raw.size() &&
           (raw[pos] == ' ' || raw[pos] == '\t' || raw[pos] == '\r' ||
            raw[pos] == '\n')) {
      ++pos;
    }
    const std::size_t name_begin = pos;
    while (pos < raw.size() &&
           ((raw[pos] >= 'a' && raw[pos] <= 'z') ||
            (raw[pos] >= 'A' && raw[pos] <= 'Z') ||
            (raw[pos] >= '0' && raw[pos] <= '9') || raw[pos] == '-' ||
            raw[pos] == ':')) {
      ++pos;
    }
    const std::string tag =
        ToLower(raw.substr(name_begin, pos - name_begin));
    if (tag.empty()) continue;

    if (closing) {
      if (tag == "a" && !open_links.empty()) {
        const auto link = open_links.back();
        open_links.pop_back();
        if (link.second) {
          stripped += "](";
          stripped += link.first;
          stripped.push_back(')');
        }
      } else if (text_detail::IsBlockTag(tag)) {
        stripped.push_back('\n');
      }
      continue;
    }

    if (tag == "a") {
      const std::string href =
          text_detail::HtmlAttribute(raw, pos, "href");
      if (!href.empty()) {
        stripped.push_back('[');
        open_links.emplace_back(href, true);
      } else {
        open_links.emplace_back(std::string{}, false);
      }
    } else if (tag == "img") {
      const std::string src =
          text_detail::HtmlAttribute(raw, pos, "src");
      const std::string alt =
          text_detail::HtmlAttribute(raw, pos, "alt");
      if (!src.empty()) {
        stripped += "![";
        stripped += alt;
        stripped += "](";
        stripped += src;
        stripped.push_back(')');
      } else if (!alt.empty()) {
        stripped += alt;
      }
    } else if (tag == "br") {
      stripped.push_back('\n');
    } else if (text_detail::IsBlockTag(tag)) {
      stripped.push_back('\n');
    }
  }
  return NormalizePlainText(DecodeHtmlEntities(stripped));
}

// Formats an ISO 8601 timestamp in the local time zone. Timestamps carrying
// UTC (or another offset) are converted before truncating to `accuracy`.
inline std::string FormatDate(const std::string& start,
                              const std::string& accuracy) {
  std::string value = Trim(start);
  if (value.empty()) return value;
  text_detail::IsoFields fields;
  if (text_detail::ParseIsoFields(value, fields)) {
    int year = fields.year;
    int month = fields.month;
    int day = fields.day;
    int hour = fields.hour;
    int minute = fields.minute;
    int second = fields.second;
    const bool convert =
        fields.has_time && (fields.iso_separator || fields.has_zone);
    if (convert) {
      std::tm local{};
      if (text_detail::ToLocalTime(fields.utc_seconds, local)) {
        year = local.tm_year + 1900;
        month = local.tm_mon + 1;
        day = local.tm_mday;
        hour = local.tm_hour;
        minute = local.tm_min;
        second = local.tm_sec;
      }
    }
    return text_detail::FormatFields(year, month, day, hour, minute, second,
                                     fields.has_time, accuracy);
  }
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
