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

std::string Subtitle(const std::string& kind, const nlohmann::json& entry,
                     const std::string& lang) {
  std::string subtitle;
  if (kind == "news") {
    subtitle = FormatDateField(entry);
  } else if (kind == "contact") {
    subtitle = entry.value("title", std::string{});
  } else if (kind == "platform") {
    subtitle = entry.value("desc", std::string{});
  }
  const std::string label = KindLabel(kind, lang);
  return subtitle.empty() ? label : label + " · " + subtitle;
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
            {"subtitle", Subtitle(kind, entry, lang)},
        };
        items.push_back(std::move(item));
      }
    }
  }

  nlohmann::json view = {
      {"type", "list"},
      {"title", Tr("搜索", "Search", lang)},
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
                          const std::string& lang, int width) {
  nlohmann::json view;
  if (kind == "news") {
    view = news_ext::DetailView(item, lang, width);
  } else if (kind == "contact") {
    view = contact_ext::DetailView(item, lang, width);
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
