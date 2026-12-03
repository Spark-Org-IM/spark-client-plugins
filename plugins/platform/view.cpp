#include "platform/view.h"

#include <algorithm>
#include <string>
#include <vector>

#include "common/text.h"

namespace spark::platform_ext {
namespace {

using plugin_common::Trim;
using plugin_common::Tr;
using plugin_common::WrapText;

constexpr int kMinWidth = 40;
constexpr int kMaxWidth = 200;

std::string Text(const nlohmann::json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  return value.is_string() ? value.get<std::string>() : std::string{};
}

std::string Wrapped(const std::string& text, int width) {
  const int limit = std::clamp(width, kMinWidth, kMaxWidth);
  std::string out;
  for (const std::string& line : WrapText(text, static_cast<std::size_t>(limit))) {
    if (!out.empty()) out.push_back('\n');
    out += line;
  }
  return Trim(out);
}

}  // namespace

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

nlohmann::json ListView(const nlohmann::json& page, const std::string& lang,
                        const std::string& query) {
  nlohmann::json items = nlohmann::json::array();
  if (page.is_object() && page.contains("items") && page.at("items").is_array()) {
    for (const auto& entry : page.at("items")) {
      if (!entry.is_object()) continue;
      const std::string slug = Text(entry, "slug");
      if (slug.empty()) continue;
      nlohmann::json item = {
          {"id", slug},
          {"title", Text(entry, "name")},
          {"subtitle", Text(entry, "desc")},
      };
      const std::string url = Text(entry, "url");
      if (!url.empty()) item["url"] = url;
      items.push_back(std::move(item));
    }
  }

  // The same input drives /platform.json?q=; the host sends the typed value
  // back as params.q on refresh and on the next page.
  nlohmann::json input = {
      {"key", "q"},
      {"label", {{"zh-cn", "搜索"}, {"en-us", "Search"}}},
      {"value", query},
  };

  nlohmann::json view = {
      {"type", "list"},
      {"title", Tr("平台", "Platforms", lang)},
      {"input", std::move(input)},
      {"items", std::move(items)},
  };
  // The cursor is the next offset; empty on the last page.
  if (page.is_object() && page.value("hasMore", false)) {
    const int limit = page.value("limit", 20);
    const int offset = page.value("offset", 0);
    view["next"] = std::to_string(offset + limit);
  }
  return view;
}

nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width) {
  const std::string name = Text(item, "name");
  const std::string desc = Wrapped(Text(item, "desc"), width);
  const std::string button = Text(item, "button");
  const std::string url = Text(item, "url");

  nlohmann::json meta = nlohmann::json::array();
  if (!button.empty()) {
    meta.push_back({{"label", Tr("按钮", "Button", lang)}, {"value", button}});
  }
  if (!url.empty()) {
    meta.push_back({{"label", Tr("链接", "Link", lang)}, {"value", url}});
  }

  nlohmann::json body = nlohmann::json::array();
  if (!desc.empty()) body.push_back({{"kind", "text"}, {"text", desc}});

  nlohmann::json view = {
      {"type", "detail"},
      {"item", Text(item, "slug")},
      {"title", name},
      {"meta", std::move(meta)},
      {"body", std::move(body)},
  };
  if (!url.empty()) view["url"] = url;
  return view;
}

}  // namespace spark::platform_ext
