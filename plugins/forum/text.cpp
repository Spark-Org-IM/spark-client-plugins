#include "forum/text.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "common/text.h"

namespace spark::forum_ext {
namespace {

bool IsCombining(char32_t cp) {
  return (cp >= 0x0300 && cp <= 0x036F) ||
         (cp >= 0x1AB0 && cp <= 0x1AFF) ||
         (cp >= 0x1DC0 && cp <= 0x1DFF) ||
         (cp >= 0x20D0 && cp <= 0x20FF) ||
         (cp >= 0xFE20 && cp <= 0xFE2F) ||
         (cp >= 0x200B && cp <= 0x200F) || cp == 0xFEFF;
}

bool IsWide(char32_t cp) {
  return (cp >= 0x1100 && cp <= 0x115F) ||
         (cp >= 0x2329 && cp <= 0x232A) ||
         (cp >= 0x2E80 && cp <= 0x303E) ||
         (cp >= 0x3041 && cp <= 0x33FF) ||
         (cp >= 0x3400 && cp <= 0x4DBF) ||
         (cp >= 0x4E00 && cp <= 0x9FFF) ||
         (cp >= 0xA000 && cp <= 0xA4CF) ||
         (cp >= 0xA960 && cp <= 0xA97F) ||
         (cp >= 0xAC00 && cp <= 0xD7A3) ||
         (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0xFE10 && cp <= 0xFE19) ||
         (cp >= 0xFE30 && cp <= 0xFE6F) ||
         (cp >= 0xFF00 && cp <= 0xFF60) ||
         (cp >= 0xFFE0 && cp <= 0xFFE6) ||
         (cp >= 0x1F300 && cp <= 0x1F64F) ||
         (cp >= 0x1F900 && cp <= 0x1F9FF) ||
         (cp >= 0x20000 && cp <= 0x3FFFD);
}

}  // namespace

std::size_t Utf8Decode(const std::string& s, std::size_t i, char32_t& cp) {
  if (i >= s.size()) {
    cp = 0;
    return 0;
  }
  const auto c = static_cast<unsigned char>(s[i]);
  if (c < 0x80) {
    cp = c;
    return 1;
  }
  int n = 0;
  char32_t v = 0;
  if ((c & 0xE0) == 0xC0) {
    n = 2;
    v = c & 0x1F;
  } else if ((c & 0xF0) == 0xE0) {
    n = 3;
    v = c & 0x0F;
  } else if ((c & 0xF8) == 0xF0) {
    n = 4;
    v = c & 0x07;
  } else {
    cp = 0xFFFD;
    return 1;
  }
  if (i + static_cast<std::size_t>(n) > s.size()) {
    cp = 0xFFFD;
    return 1;
  }
  for (int k = 1; k < n; ++k) {
    const auto cc = static_cast<unsigned char>(s[i + k]);
    if ((cc & 0xC0) != 0x80) {
      cp = 0xFFFD;
      return 1;
    }
    v = (v << 6) | (cc & 0x3F);
  }
  cp = v;
  return static_cast<std::size_t>(n);
}

std::size_t CodePointWidth(char32_t cp) {
  if (cp == 0) return 0;
  if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return 0;
  if (IsCombining(cp)) return 0;
  if (IsWide(cp)) return 2;
  return 1;
}

int DisplayWidth(const std::string& text) {
  int width = 0;
  for (std::size_t i = 0; i < text.size();) {
    char32_t cp = 0;
    const std::size_t consumed = Utf8Decode(text, i, cp);
    if (consumed == 0) break;
    width += static_cast<int>(CodePointWidth(cp));
    i += consumed;
  }
  return width;
}

std::vector<std::string> WrapText(const std::string& text, std::size_t width) {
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

std::vector<std::string> SplitLines(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) out.push_back(line);
  if (!text.empty() && text.back() == '\n') out.emplace_back();
  return out;
}

std::string Trim(const std::string& s) {
  const auto begin = s.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return {};
  const auto end = s.find_last_not_of(" \t\r\n");
  return s.substr(begin, end - begin + 1);
}

std::string ToLower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

std::string Tr(const std::string& zh, const std::string& en,
               const std::string& lang) {
  return ToLower(Trim(lang)).rfind("en", 0) == 0 ? en : zh;
}

std::string DecodeHtmlEntities(const std::string& input) {
  return spark::plugin_common::DecodeHtmlEntities(input);
}

std::string StripHtml(const std::string& html) {
  return spark::plugin_common::StripHtml(html);
}

namespace {

struct HtmlNode {
  std::string tag;
  std::string text;
  std::map<std::string, std::string> attrs;
  std::vector<std::unique_ptr<HtmlNode>> children;
};

bool IsVoidTag(const std::string& tag) {
  return tag == "area" || tag == "base" || tag == "br" || tag == "col" ||
         tag == "embed" || tag == "hr" || tag == "img" || tag == "input" ||
         tag == "link" || tag == "meta" || tag == "param" ||
         tag == "source" || tag == "track" || tag == "wbr";
}

std::map<std::string, std::string> ParseHtmlAttributes(
    const std::string& body, std::size_t start) {
  std::map<std::string, std::string> attrs;
  std::size_t i = start;
  while (i < body.size()) {
    while (i < body.size() &&
           (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' ||
            body[i] == '\n' || body[i] == '/')) {
      ++i;
    }
    if (i >= body.size()) break;
    const std::size_t name_begin = i;
    while (i < body.size() && body[i] != '=' && body[i] != ' ' &&
           body[i] != '\t' && body[i] != '\r' && body[i] != '\n' &&
           body[i] != '/' && body[i] != '>') {
      ++i;
    }
    const std::string name =
        ToLower(body.substr(name_begin, i - name_begin));
    while (i < body.size() &&
           (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' ||
            body[i] == '\n')) {
      ++i;
    }
    std::string value;
    if (i < body.size() && body[i] == '=') {
      ++i;
      while (i < body.size() &&
             (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' ||
              body[i] == '\n')) {
        ++i;
      }
      if (i < body.size() && (body[i] == '"' || body[i] == '\'')) {
        const char quote = body[i++];
        const std::size_t value_begin = i;
        while (i < body.size() && body[i] != quote) ++i;
        value = body.substr(value_begin, i - value_begin);
        if (i < body.size()) ++i;
      } else {
        const std::size_t value_begin = i;
        while (i < body.size() && body[i] != ' ' && body[i] != '\t' &&
               body[i] != '\r' && body[i] != '\n') {
          ++i;
        }
        value = body.substr(value_begin, i - value_begin);
      }
    }
    if (!name.empty()) attrs[name] = DecodeHtmlEntities(value);
  }
  return attrs;
}

HtmlNode ParseHtml(const std::string& html) {
  HtmlNode root;
  std::vector<HtmlNode*> stack{&root};
  auto append_text = [&stack](const std::string& raw) {
    if (raw.empty()) return;
    HtmlNode* parent = stack.back();
    if (!parent->children.empty() &&
        parent->children.back()->tag.empty()) {
      parent->children.back()->text += raw;
    } else {
      auto node = std::make_unique<HtmlNode>();
      node->text = raw;
      parent->children.push_back(std::move(node));
    }
  };

  for (std::size_t i = 0; i < html.size();) {
    const std::size_t lt = html.find('<', i);
    if (lt == std::string::npos) {
      append_text(html.substr(i));
      break;
    }
    if (lt > i) append_text(html.substr(i, lt - i));

    if (html.compare(lt, 4, "<!--") == 0) {
      const std::size_t comment_end = html.find("-->", lt + 4);
      i = comment_end == std::string::npos ? html.size() : comment_end + 3;
      continue;
    }
    const std::size_t gt = html.find('>', lt + 1);
    if (gt == std::string::npos) {
      append_text(html.substr(lt));
      break;
    }
    std::string raw = Trim(html.substr(lt + 1, gt - lt - 1));
    i = gt + 1;
    if (raw.empty() || raw.front() == '!' || raw.front() == '?') continue;

    if (raw.front() == '/') {
      const std::string name = ToLower(Trim(raw.substr(1)));
      for (std::size_t k = stack.size(); k > 1; --k) {
        if (stack[k - 1]->tag == name) {
          stack.resize(k - 1);
          break;
        }
      }
      continue;
    }

    const bool self_closing = raw.back() == '/';
    if (self_closing) raw.pop_back();
    raw = Trim(raw);
    std::size_t pos = 0;
    if (pos >= raw.size()) continue;
    const char first = raw[pos];
    if (!((first >= 'a' && first <= 'z') ||
          (first >= 'A' && first <= 'Z'))) {
      continue;
    }
    const std::size_t name_begin = pos;
    while (pos < raw.size() &&
           ((raw[pos] >= 'a' && raw[pos] <= 'z') ||
            (raw[pos] >= 'A' && raw[pos] <= 'Z') ||
            (raw[pos] >= '0' && raw[pos] <= '9') || raw[pos] == '-' ||
            raw[pos] == ':')) {
      ++pos;
    }
    const std::string name =
        ToLower(raw.substr(name_begin, pos - name_begin));
    auto node = std::make_unique<HtmlNode>();
    node->tag = name;
    node->attrs = ParseHtmlAttributes(raw, pos);
    HtmlNode* child = node.get();
    stack.back()->children.push_back(std::move(node));
    if (!self_closing && !IsVoidTag(name)) stack.push_back(child);
  }
  return root;
}

bool IsWhitespaceChar(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string CollapseInlineWhitespace(const std::string& raw) {
  const std::string decoded = DecodeHtmlEntities(raw);
  std::string out;
  out.reserve(decoded.size());
  bool pending_space = false;
  for (char c : decoded) {
    if (IsWhitespaceChar(c)) {
      pending_space = true;
      continue;
    }
    if (pending_space) out.push_back(' ');
    pending_space = false;
    out.push_back(c);
  }
  if (pending_space) out.push_back(' ');
  return out;
}

std::string RawText(const HtmlNode& node) {
  if (node.tag.empty()) return DecodeHtmlEntities(node.text);
  if (node.tag == "br") return "\n";
  std::string out;
  for (const auto& child : node.children) out += RawText(*child);
  return out;
}

void RenderNode(const HtmlNode& node, std::string& out);

void RenderChildren(const HtmlNode& node, std::string& out) {
  for (const auto& child : node.children) RenderNode(*child, out);
}

void BlockBreak(std::string& out) {
  std::size_t end = out.size();
  while (end > 0 && (out[end - 1] == '\n' || out[end - 1] == ' ')) --end;
  if (end == 0) {
    out.clear();
    return;
  }
  out.resize(end);
  out += "\n\n";
}

std::string TrimEnd(std::string line) {
  while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
    line.pop_back();
  }
  return line;
}

std::string Cleanup(const std::string& raw) {
  std::string normalized = raw;
  std::string replaced;
  replaced.reserve(normalized.size());
  for (std::size_t i = 0; i < normalized.size(); ++i) {
    if (normalized[i] == '\r') {
      if (i + 1 < normalized.size() && normalized[i + 1] == '\n') ++i;
      replaced.push_back('\n');
    } else {
      replaced.push_back(normalized[i]);
    }
  }
  normalized = std::move(replaced);
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (true) {
    const std::size_t newline = normalized.find('\n', start);
    if (newline == std::string::npos) {
      lines.push_back(TrimEnd(normalized.substr(start)));
      break;
    }
    lines.push_back(TrimEnd(normalized.substr(start, newline - start)));
    start = newline + 1;
  }
  std::vector<std::string> result;
  bool previous_blank = false;
  for (const std::string& line : lines) {
    bool blank = true;
    for (char c : line) {
      if (!IsWhitespaceChar(c)) {
        blank = false;
        break;
      }
    }
    if (blank) {
      if (!result.empty() && !previous_blank) {
        result.push_back("");
        previous_blank = true;
      }
    } else {
      result.push_back(line);
      previous_blank = false;
    }
  }
  while (!result.empty() && result.back().empty()) result.pop_back();
  std::string out;
  for (std::size_t i = 0; i < result.size(); ++i) {
    if (i != 0) out.push_back('\n');
    out += result[i];
  }
  return out;
}

void WrapInline(const HtmlNode& node, std::string& out, const std::string& open,
                const std::string& close) {
  std::string inner;
  RenderChildren(node, inner);
  const std::string trimmed = Trim(inner);
  if (trimmed.empty()) return;
  if (!inner.empty() && IsWhitespaceChar(inner.front()) && !out.empty() &&
      !IsWhitespaceChar(out.back())) {
    out.push_back(' ');
  }
  out += open;
  out += trimmed;
  out += close;
  if (!inner.empty() && IsWhitespaceChar(inner.back())) out.push_back(' ');
}

std::string UrlAttribute(const std::string& value) {
  std::string out;
  out.reserve(value.size() + 8);
  for (char c : value) {
    if (c == ' ') {
      out += "%20";
    } else if (c == ')') {
      out += "%29";
    } else {
      out.push_back(c);
    }
  }
  return out;
}

void RenderLink(const HtmlNode& node, std::string& out) {
  auto it = node.attrs.find("href");
  const std::string href =
      it == node.attrs.end() ? std::string{} : Trim(it->second);
  std::string inner;
  RenderChildren(node, inner);
  const std::string label = Trim(inner);
  if (href.empty()) {
    out += label;
    return;
  }
  const bool http = href.rfind("http://", 0) == 0 ||
                    href.rfind("https://", 0) == 0;
  if (http && (label.empty() || label == href)) {
    out += href;
    return;
  }
  if (ToLower(href).rfind("mailto:", 0) == 0) {
    const std::string address = href.substr(7);
    if (label.empty() || label == address) {
      out += address;
      return;
    }
  }
  std::string text = label.empty() ? href : label;
  std::string escaped;
  for (char c : text) {
    if (c == '[' || c == ']') {
      escaped.push_back('\\');
      escaped.push_back(c);
    } else if (c == '\n') {
      escaped.push_back(' ');
    } else {
      escaped.push_back(c);
    }
  }
  out.push_back('[');
  out += escaped;
  out += "](";
  out += UrlAttribute(href);
  out.push_back(')');
}

void RenderImage(const HtmlNode& node, std::string& out) {
  auto src_it = node.attrs.find("src");
  const std::string src =
      src_it == node.attrs.end() ? std::string{} : Trim(src_it->second);
  if (src.empty()) return;
  auto alt_it = node.attrs.find("alt");
  const std::string alt = alt_it == node.attrs.end() ? std::string{} : alt_it->second;
  out += "![";
  for (char c : alt) {
    if (c == ']') out.push_back('\\');
    out.push_back(c);
  }
  out += "](";
  out += UrlAttribute(src);
  out.push_back(')');
}

void RenderList(const HtmlNode& node, std::string& out, bool ordered) {
  BlockBreak(out);
  int index = 1;
  for (const auto& child : node.children) {
    if (child->tag != "li") {
      bool non_blank = false;
      for (char c : child->text) {
        if (!IsWhitespaceChar(c)) {
          non_blank = true;
          break;
        }
      }
      if (!child->tag.empty() || non_blank) RenderNode(*child, out);
      continue;
    }
    const std::string marker =
        ordered ? std::to_string(index++) + ". " : "- ";
    std::string inner;
    for (const auto& part : child->children) {
      if (part->tag == "ul") {
        RenderList(*part, inner, false);
      } else if (part->tag == "ol") {
        RenderList(*part, inner, true);
      } else {
        RenderNode(*part, inner);
      }
    }
    const std::string cleaned = Cleanup(inner);
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (true) {
      const std::size_t newline = cleaned.find('\n', start);
      if (newline == std::string::npos) {
        lines.push_back(cleaned.substr(start));
        break;
      }
      lines.push_back(cleaned.substr(start, newline - start));
      start = newline + 1;
    }
    out += marker;
    if (!lines.empty()) out += lines.front();
    out.push_back('\n');
    for (std::size_t i = 1; i < lines.size(); ++i) {
      bool blank = true;
      for (char c : lines[i]) {
        if (!IsWhitespaceChar(c)) {
          blank = false;
          break;
        }
      }
      if (blank) continue;
      out += "  ";
      out += lines[i];
      out.push_back('\n');
    }
  }
  BlockBreak(out);
}

void RenderQuote(const HtmlNode& node, std::string& out) {
  std::string inner;
  RenderChildren(node, inner);
  const std::string body = Cleanup(inner);
  if (body.empty()) return;
  BlockBreak(out);
  std::size_t start = 0;
  while (true) {
    const std::size_t newline = body.find('\n', start);
    const std::string line = newline == std::string::npos
                                 ? body.substr(start)
                                 : body.substr(start, newline - start);
    bool blank = true;
    for (char c : line) {
      if (!IsWhitespaceChar(c)) {
        blank = false;
        break;
      }
    }
    if (blank) {
      out += ">\n";
    } else {
      out += "> ";
      out += line;
      out.push_back('\n');
    }
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
  BlockBreak(out);
}

std::string CodeLanguage(const HtmlNode& pre) {
  auto from_class = [](const std::string& value) -> std::string {
    std::size_t pos = 0;
    while (true) {
      const std::size_t found = value.find("language-", pos);
      const std::size_t lang_found = value.find("lang-", pos);
      std::size_t at = std::min(found, lang_found);
      std::size_t prefix = 0;
      if (at == std::string::npos) return {};
      if (at == found) {
        prefix = 9;
      } else if (at == lang_found) {
        // Do not match the "lang-" inside "language-".
        if (at >= 3 && value.compare(at - 3, 3, "age") == 0) {
          pos = at + 4;
          continue;
        }
        prefix = 5;
      }
      pos = at + prefix;
      std::string language;
      while (pos < value.size()) {
        const char c = value[pos];
        const bool ok = (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '+' ||
                        c == '-';
        if (!ok) break;
        language.push_back(c);
        ++pos;
      }
      if (!language.empty()) return language;
    }
  };
  auto pre_class = pre.attrs.find("class");
  if (pre_class != pre.attrs.end()) {
    const std::string language = from_class(pre_class->second);
    if (!language.empty()) return language;
  }
  auto data_lang = pre.attrs.find("data-lang");
  if (data_lang != pre.attrs.end()) {
    const std::string language = from_class("lang-" + data_lang->second);
    if (!language.empty()) return language;
  }
  for (const auto& child : pre.children) {
    if (child->tag != "code") continue;
    auto code_class = child->attrs.find("class");
    if (code_class != child->attrs.end()) {
      return from_class(code_class->second);
    }
  }
  return {};
}

std::string InlineCode(const std::string& raw) {
  const std::string decoded = DecodeHtmlEntities(raw);
  std::string text;
  bool pending_space = false;
  for (char c : decoded) {
    if (IsWhitespaceChar(c)) {
      pending_space = true;
      continue;
    }
    if (pending_space && !text.empty()) text.push_back(' ');
    pending_space = false;
    text.push_back(c);
  }
  const std::string trimmed = Trim(text);
  if (trimmed.empty()) return {};
  std::size_t longest = 0;
  for (std::size_t i = 0; i < trimmed.size();) {
    if (trimmed[i] != '`') {
      ++i;
      continue;
    }
    const std::size_t begin = i;
    while (i < trimmed.size() && trimmed[i] == '`') ++i;
    longest = std::max(longest, i - begin);
  }
  const std::string fence(longest + 1, '`');
  const std::string pad =
      (!trimmed.empty() && (trimmed.front() == '`' || trimmed.back() == '`'))
          ? " "
          : "";
  return fence + pad + trimmed + pad + fence;
}

void RenderCodeBlock(const HtmlNode& node, std::string& out) {
  std::string code = RawText(node);
  while (!code.empty() && code.front() == '\n') code.erase(code.begin());
  while (!code.empty() && code.back() == '\n') code.pop_back();
  if (code.empty()) return;
  const std::string language = CodeLanguage(node);
  std::size_t longest = 0;
  for (std::size_t i = 0; i < code.size();) {
    if (code[i] != '`') {
      ++i;
      continue;
    }
    const std::size_t begin = i;
    while (i < code.size() && code[i] == '`') ++i;
    longest = std::max(longest, i - begin);
  }
  const std::string fence(std::max<std::size_t>(3, longest + 1), '`');
  BlockBreak(out);
  out += fence;
  out += language;
  out.push_back('\n');
  std::string normalized;
  normalized.reserve(code.size());
  for (std::size_t i = 0; i < code.size(); ++i) {
    if (code[i] == '\r') {
      if (i + 1 < code.size() && code[i + 1] == '\n') ++i;
      normalized.push_back('\n');
    } else {
      normalized.push_back(code[i]);
    }
  }
  out += normalized;
  out.push_back('\n');
  out += fence;
  BlockBreak(out);
}

void RenderNode(const HtmlNode& node, std::string& out) {
  const std::string& tag = node.tag;
  if (tag.empty()) {
    out += CollapseInlineWhitespace(node.text);
    return;
  }
  if (tag == "br") {
    out.push_back('\n');
  } else if (tag == "p" || tag == "div" || tag == "section" ||
             tag == "article" || tag == "header" || tag == "footer") {
    BlockBreak(out);
    RenderChildren(node, out);
    BlockBreak(out);
  } else if (tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' &&
             tag[1] <= '6') {
    BlockBreak(out);
    const int level = tag[1] - '0';
    out.append(static_cast<std::size_t>(level), '#');
    out.push_back(' ');
    RenderChildren(node, out);
    BlockBreak(out);
  } else if (tag == "strong" || tag == "b") {
    WrapInline(node, out, "**", "**");
  } else if (tag == "em" || tag == "i") {
    WrapInline(node, out, "*", "*");
  } else if (tag == "del" || tag == "s" || tag == "strike") {
    WrapInline(node, out, "~~", "~~");
  } else if (tag == "code") {
    out += InlineCode(RawText(node));
  } else if (tag == "pre") {
    RenderCodeBlock(node, out);
  } else if (tag == "a") {
    RenderLink(node, out);
  } else if (tag == "img") {
    RenderImage(node, out);
  } else if (tag == "ul") {
    RenderList(node, out, false);
  } else if (tag == "ol") {
    RenderList(node, out, true);
  } else if (tag == "blockquote") {
    RenderQuote(node, out);
  } else if (tag == "hr") {
    BlockBreak(out);
    out += "---";
    BlockBreak(out);
  } else {
    RenderChildren(node, out);
  }
}

}  // namespace

std::string HtmlToMarkdown(const std::string& html) {
  if (Trim(html).empty()) return {};
  const HtmlNode root = ParseHtml(html);
  std::string out;
  RenderChildren(root, out);
  return Cleanup(out);
}

}  // namespace spark::forum_ext
