#include "service-source/view.h"

#include <algorithm>
#include <string>
#include <utility>

#include "common/text.h"

namespace spark::service_source_ext {
namespace {

using plugin_common::Tr;
using plugin_common::WrapText;

constexpr int kMinWidth = 40;
constexpr int kMaxWidth = 200;

std::string Text(const nlohmann::json& object, const std::string& key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  return value.is_string() ? value.get<std::string>() : std::string{};
}

std::string Override(const nlohmann::json& info, const std::string& key) {
  if (!info.is_object() || !info.contains("overrides") ||
      !info.at("overrides").is_object()) {
    return {};
  }
  return Text(info.at("overrides"), key);
}

bool CanManage(const nlohmann::json& info) {
  return info.is_object() && info.value("can_manage", false);
}

std::string Wrapped(const std::string& text, int width) {
  const int limit = std::clamp(width, kMinWidth, kMaxWidth);
  std::string out;
  for (const std::string& line :
       WrapText(text, static_cast<std::size_t>(limit))) {
    if (!out.empty()) out.push_back('\n');
    out += line;
  }
  return plugin_common::Trim(out);
}

std::string NotSet(const std::string& lang) {
  return Tr("（未设置）", "(not set)", lang);
}

std::string DisplayAddress(const std::string& address,
                           const std::string& lang) {
  return address.empty() ? NotSet(lang) : address;
}

// The automatic value is only known when no manual override is active: the
// effective address then is the automatic one. With an override the host does
// not expose the value underneath, so say where it comes from instead of
// inventing one.
std::string AutoValue(const nlohmann::json& info, const std::string& item,
                      const std::string& lang) {
  if (!Override(info, item).empty()) {
    if (item == "sync") {
      return Tr("客户端内置默认（当前被手动值覆盖）",
                "Built-in default (currently overridden)", lang);
    }
    return Tr("由服务源决定（当前被手动值覆盖）",
              "Comes from the service source (currently overridden)", lang);
  }
  return DisplayAddress(Text(info, item), lang);
}

std::string Title(const std::string& item, const std::string& lang) {
  if (item == "main") return Tr("主服务器", "Main server", lang);
  if (item == "status") return Tr("状态页", "Status page", lang);
  if (item == "forum") return Tr("论坛", "Forum", lang);
  if (item == "sync") return Tr("服务源（services.json）",
                                "Service source (services.json)", lang);
  if (item == "sync-now") return Tr("立即同步", "Sync now", lang);
  return item;
}

std::string Description(const std::string& item, const std::string& lang) {
  if (item == "main") {
    return Tr("主站地址修改后立即生效；之后如果服务源提供了新地址，会再次覆盖。",
              "A new main address takes effect immediately; a later sync may "
              "override it again.",
              lang);
  }
  if (item == "status") {
    return Tr("状态页地址只影响客户端里的状态入口，不改变主站连接。",
              "The status address only changes the status entry in the client; "
              "it does not affect the main connection.",
              lang);
  }
  if (item == "forum") {
    return Tr("更换论坛地址前，客户端会用现有令牌探测；探测失败时会提示。",
              "Before switching the forum address the client probes it with the "
              "current token and reports a failure.",
              lang);
  }
  if (item == "sync") {
    return Tr("服务源留空即恢复默认；修改后下一次同步会从新地址拉取。",
              "Leave the service source empty to restore the default; the next "
              "sync fetches from the new address.",
              lang);
  }
  return {};
}

std::string ReadOnlyNote(const std::string& lang) {
  return Tr("当前客户端只能查看，升级后可在此修改。",
            "This client can only view the addresses; upgrade to edit them "
            "here.",
            lang);
}

}  // namespace

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

nlohmann::json ListView(const nlohmann::json& info, const std::string& lang) {
  nlohmann::json items = nlohmann::json::array();

  const auto add = [&](const std::string& id, const std::string& subtitle) {
    items.push_back({{"id", id},
                     {"title", Title(id, lang)},
                     {"subtitle", subtitle}});
  };

  const auto service_line = [&](const std::string& id) {
    std::string subtitle = DisplayAddress(Text(info, id), lang);
    if (!Override(info, id).empty()) {
      subtitle += Tr("（手动）", " (manual)", lang);
    }
    return subtitle;
  };

  add("main", service_line("main"));
  add("status", service_line("status"));
  add("forum", service_line("forum"));
  add("sync", DisplayAddress(Text(info, "sync"), lang));
  add("sync-now", Tr("从服务源拉取并应用地址",
                     "Fetch and apply addresses from the service source",
                     lang));

  return {{"type", "list"},
          {"title", Tr("服务源", "Service source", lang)},
          {"items", std::move(items)}};
}

nlohmann::json DetailView(const nlohmann::json& info, const std::string& item,
                          const std::string& lang, int width) {
  const std::string current = Text(info, item);
  const std::string manual = Override(info, item);

  nlohmann::json meta = nlohmann::json::array({
      {{"label", Tr("当前地址", "Current address", lang)},
       {"value", DisplayAddress(current, lang)}},
      {{"label", Tr("服务源/自动值", "Source / automatic value", lang)},
       {"value", AutoValue(info, item, lang)}},
      {{"label", Tr("手动值（空=自动）", "Manual value (empty = automatic)",
                    lang)},
       {"value", manual.empty() ? Tr("（自动）", "(automatic)", lang) : manual}},
  });

  nlohmann::json body = nlohmann::json::array();
  const std::string description = Wrapped(Description(item, lang), width);
  if (!description.empty()) {
    body.push_back({{"kind", "text"}, {"text", description}});
  }
  if (!CanManage(info)) {
    body.push_back(
        {{"kind", "text"}, {"text", Wrapped(ReadOnlyNote(lang), width)}});
  }

  nlohmann::json view = {
      {"type", "detail"},
      {"item", item},
      {"title", Title(item, lang)},
      {"meta", std::move(meta)},
      {"body", std::move(body)},
  };
  if (CanManage(info)) {
    view["form"] = {
        {"action", "save"},
        {"item", item},
        {"title", Tr("修改", "Edit", lang)},
        {"fields",
         nlohmann::json::array({
             {{"key", "value"},
              {"label",
               Tr("地址（留空=自动）", "Address (empty = automatic)", lang)},
              {"type", "text"},
              {"initial", manual}},
         })},
    };
  }
  return view;
}

nlohmann::json SyncView(const nlohmann::json& info, const std::string& lang) {
  std::string text = Tr(
      "会从当前服务源（services.json）拉取地址并应用；结果会以通知显示。",
      "Fetches addresses from the current service source (services.json) and "
      "applies them; the result is shown as a notification.",
      lang);
  if (!CanManage(info)) {
    text += "\n\n";
    text += ReadOnlyNote(lang);
  }

  nlohmann::json view = {
      {"type", "text"},
      {"title", Title("sync-now", lang)},
      {"text", text},
  };
  if (CanManage(info)) {
    view["form"] = {
        {"action", "sync"},
        {"title", Tr("立即同步", "Sync now", lang)},
        {"fields", nlohmann::json::array()},
    };
  }
  return view;
}

}  // namespace spark::service_source_ext
