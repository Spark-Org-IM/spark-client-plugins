#include "home/view.h"

#include <algorithm>
#include <string>
#include <vector>

#include "common/text.h"
#include "news/view.h"

namespace spark::home_ext {
namespace {

using plugin_common::FormatDateField;
using plugin_common::Tr;

constexpr std::size_t kMaxItems = 12;

std::string Text(const nlohmann::json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  return value.is_string() ? value.get<std::string>() : std::string{};
}

std::string DateOf(const nlohmann::json& entry) {
  return FormatDateField(entry);
}

nlohmann::json Item(const std::string& slug, const std::string& title,
                    const std::string& subtitle, const std::string& url,
                    bool pinned, const std::string& lang) {
  nlohmann::json item = {
      {"id", "news:" + slug},
      {"title", title},
      {"subtitle", subtitle},
  };
  if (pinned) item["badge"] = Tr("置顶", "Pinned", lang);
  // The index rows carry the canonical link; older documents may omit it, so
  // keep the site anchor as a fallback.
  item["url"] = url.empty() ? "/news#news-" + slug : url;
  return item;
}

}  // namespace

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

nlohmann::json HomeView(const nlohmann::json& site, const nlohmann::json& picks,
                        const nlohmann::json& latest, const std::string& lang) {
  nlohmann::json items = nlohmann::json::array();
  std::vector<std::string> seen;

  // Pinned picks first, in their configured order.
  if (picks.is_object() && picks.contains("items") &&
      picks.at("items").is_array()) {
    for (const auto& entry : picks.at("items")) {
      if (!entry.is_object()) continue;
      const std::string slug = entry.value("slug", std::string{});
      if (slug.empty()) continue;
      if (std::find(seen.begin(), seen.end(), slug) != seen.end()) continue;
      seen.push_back(slug);
      items.push_back(Item(slug, entry.value("title", slug), std::string{},
                           entry.value("url", std::string{}), true, lang));
    }
  }

  if (latest.is_object() && latest.contains("items") &&
      latest.at("items").is_array()) {
    for (const auto& entry : latest.at("items")) {
      if (!entry.is_object()) continue;
      const std::string slug = entry.value("slug", std::string{});
      if (slug.empty()) continue;
      if (std::find(seen.begin(), seen.end(), slug) != seen.end()) continue;
      seen.push_back(slug);
      items.push_back(Item(slug, entry.value("title", slug), DateOf(entry),
                           entry.value("url", std::string{}), false, lang));
      if (items.size() >= kMaxItems) break;
    }
  }

  std::string title = Text(site, "name");
  if (title.empty()) title = Tr("主页", "Home", lang);

  nlohmann::json view = {
      {"type", "list"},
      {"title", title},
      {"items", std::move(items)},
  };
  return view;
}

nlohmann::json DetailView(const std::string& slug, const nlohmann::json& news,
                          const std::string& lang, int width) {
  nlohmann::json view = news_ext::DetailView(news, lang, width);
  if (view.is_object()) view["item"] = "news:" + slug;
  return view;
}

}  // namespace spark::home_ext
