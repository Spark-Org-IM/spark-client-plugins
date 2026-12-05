#include "search/view.h"

#include <algorithm>
#include <string>
#include <vector>

#include "common/text.h"
#include "contact/view.h"
#include "news/view.h"
#include "platform/view.h"

namespace spark::search_ext {
namespace {

using plugin_common::FormatDateField;
using plugin_common::Tr;

std::string KindLabel(const std::string& kind, const std::string& lang) {
  if (kind == "news") return Tr("新闻", "News", lang);
  if (kind == "contact") return Tr("联系", "Contact", lang);
  if (kind == "platform") return Tr("平台", "Platform", lang);
  return kind;
}

// List rows are single-line: turn the server's multi-line snippet into one
// line so a stray newline cannot break the TUI layout.
std::string Flatten(const std::string& text) {
  std::string out;
  bool pending_space = false;
  for (const char c : text) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      pending_space = !out.empty();
      continue;
    }
    if (pending_space) {
      out.push_back(' ');
      pending_space = false;
    }
    out.push_back(c);
  }
  return out;
}

// With `snippet=true` the server sends the matched context; that explains why
// a row matched and is more useful than the per-kind metadata. The kind itself
// is rendered as the row badge.
std::string Subtitle(const std::string& kind, const nlohmann::json& entry) {
  const std::string snippet = Flatten(entry.value("snippet", std::string{}));
  if (!snippet.empty()) return snippet;
  if (kind == "news") return FormatDateField(entry);
  if (kind == "contact") return entry.value("title", std::string{});
  if (kind == "platform") return entry.value("desc", std::string{});
  return {};
}

// The server echoes the searched categories in `kinds`; a single value means
// the search is scoped to that category (the `kind` setting).
std::string ScopeLabel(const nlohmann::json& page, const std::string& lang) {
  if (!page.is_object() || !page.contains("kinds") ||
      !page.at("kinds").is_array() || page.at("kinds").size() != 1 ||
      !page.at("kinds").at(0).is_string()) {
    return {};
  }
  const std::string kind = page.at("kinds").at(0).get<std::string>();
  if (kind != "news" && kind != "contact" && kind != "platform") return {};
  return KindLabel(kind, lang);
}

}  // namespace

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

nlohmann::json ListView(const nlohmann::json& page, const std::string& lang,
                        const std::string& query) {
  nlohmann::json input = {
      {"key", "q"},
      {"label", {{"zh-cn", "搜索"}, {"en-us", "Search"}}},
      {"value", query},
  };

  nlohmann::json items = nlohmann::json::array();
  if (page.is_object() && page.contains("groups") &&
      page.at("groups").is_object()) {
    for (const char* kind : {"news", "contact", "platform"}) {
      if (!page.at("groups").contains(kind)) continue;
      const nlohmann::json& group = page.at("groups").at(kind);
      if (!group.is_object() || !group.contains("items") ||
          !group.at("items").is_array()) {
        continue;
      }
      for (const auto& entry : group.at("items")) {
        if (!entry.is_object()) continue;
        const std::string slug = entry.value("slug", std::string{});
        if (slug.empty()) continue;
        nlohmann::json item = {
            {"id", std::string(kind) + ":" + slug},
            {"title", entry.value("title", entry.value("name", slug))},
            {"subtitle", Subtitle(kind, entry)},
            {"badge", KindLabel(kind, lang)},
        };
        items.push_back(std::move(item));
      }
    }
  }

  // "Search · News · 7 results": the scope comes from the server's `kinds`
  // echo, the count from its `total`.
  std::string title = Tr("搜索", "Search", lang);
  const std::string scope = ScopeLabel(page, lang);
  if (!scope.empty()) title += " · " + scope;
  if (page.is_object() && page.contains("total") &&
      page.at("total").is_number_integer()) {
    const int total = page.at("total").get<int>();
    title += " · " + std::to_string(total) + " " +
             (total == 1 ? Tr("条结果", "result", lang)
                         : Tr("条结果", "results", lang));
  }

  nlohmann::json view = {
      {"type", "list"},
      {"title", std::move(title)},
      {"input", std::move(input)},
      {"items", std::move(items)},
  };
  if (page.is_object() && page.value("hasMore", false)) {
    const int limit = page.value("limit", 20);
    const int offset = page.value("offset", 0);
    view["next"] = std::to_string(offset + limit);
  }
  return view;
}

nlohmann::json DetailView(const std::string& kind, const nlohmann::json& item,
                          const std::string& lang, int width,
                          const std::string& base_url) {
  nlohmann::json view;
  if (kind == "news") {
    view = news_ext::DetailView(item, lang, width);
  } else if (kind == "contact") {
    view = contact_ext::DetailView(item, lang, width, base_url);
  } else if (kind == "platform") {
    view = platform_ext::DetailView(item, lang, width);
  } else {
    return ErrorView(Tr("未知的条目类型: ", "Unknown result kind: ", lang) +
                     kind);
  }
  // Keep the "kind:slug" id so Back() returns to the search list.
  if (view.is_object()) {
    view["item"] = kind + ":" + item.value("slug", std::string{});
  }
  return view;
}

}  // namespace spark::search_ext
