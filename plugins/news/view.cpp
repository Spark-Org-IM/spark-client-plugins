#include "news/view.h"

#include <algorithm>
#include <string>
#include <vector>

#include "common/text.h"

namespace spark::news_ext {
namespace {

using plugin_common::FormatDateField;
using plugin_common::StripHtml;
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
  for (const std::string& line :
       WrapText(text, static_cast<std::size_t>(limit))) {
    if (!out.empty()) out.push_back('\n');
    out += line;
  }
  return out;
}

std::string JoinImageUrls(const nlohmann::json& images) {
  if (!images.is_array()) return {};
  std::string out;
  for (const auto& image : images) {
    if (!image.is_object()) continue;
    const std::string url = image.value("url", std::string{});
    if (url.empty()) continue;
    if (!out.empty()) out += " ";
    out += url;
  }
  return out;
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
          {"title", Text(entry, "title")},
          {"subtitle", FormatDateField(entry)},
      };
      if (!entry.value("active", true)) {
        item["badge"] = Tr("停用", "Inactive", lang);
      }
      const std::string url = Text(entry, "url");
      if (!url.empty()) item["url"] = url;
      items.push_back(std::move(item));
    }
  }

  nlohmann::json view = {
      {"type", "list"},
      {"title", Tr("新闻", "News", lang)},
      {"input",
       {{"key", "q"},
        {"label",
         {{"zh-cn", "搜索标题或内容"}, {"en-us", "Search title or text"}}},
        {"value", query}}},
      {"items", std::move(items)},
  };
  if (page.is_object() && page.value("hasMore", false)) {
    const int limit = page.value("limit", 20);
    const int offset = page.value("offset", 0);
    view["next"] = std::to_string(offset + limit);
  }
  return view;
}

nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width) {
  nlohmann::json meta = nlohmann::json::array();
  const std::string date = FormatDateField(item);
  if (!date.empty()) {
    meta.push_back({{"label", Tr("日期", "Date", lang)}, {"value", date}});
  }
  if (item.is_object() && item.contains("place") &&
      item.at("place").is_object()) {
    const auto& place = item.at("place");
    std::string value = place.value("desc", std::string{});
    const std::string geo = place.value("geo", std::string{});
    if (!geo.empty()) {
      if (!value.empty()) value += " · ";
      value += geo;
    }
    if (!value.empty()) {
      meta.push_back({{"label", Tr("地点", "Place", lang)}, {"value", value}});
    }
  }
  if (item.is_object() && item.contains("images")) {
    const std::string images = JoinImageUrls(item.at("images"));
    if (!images.empty()) {
      meta.push_back(
          {{"label", Tr("图片", "Images", lang)}, {"value", images}});
    }
  }
  if (item.is_object() && !item.value("active", true)) {
    meta.push_back({{"label", Tr("状态", "Status", lang)},
                    {"value", Tr("停用", "Inactive", lang)}});
  }

  const std::string body = Wrapped(StripHtml(Text(item, "desc")), width);
  nlohmann::json blocks = nlohmann::json::array();
  if (!body.empty()) blocks.push_back({{"kind", "text"}, {"text", body}});

  nlohmann::json view = {
      {"type", "detail"},
      {"item", Text(item, "slug")},
      {"title", Text(item, "title")},
      {"meta", std::move(meta)},
      {"body", std::move(blocks)},
  };
  const std::string url = Text(item, "url");
  if (!url.empty()) view["url"] = url;
  return view;
}

}  // namespace spark::news_ext
