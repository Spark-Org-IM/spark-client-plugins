#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "service-source/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "service-source test failed: %s\n", message);
  return 1;
}

const nlohmann::json kInfo = nlohmann::json::parse(R"({
  "can_manage": true,
  "main": "https://spark.example",
  "status": "https://status.example",
  "forum": "https://forum.example",
  "sync": "https://example.example/services.json",
  "overrides": {"main": "https://custom.example", "status": "",
                "forum": "", "sync": ""}})");

const nlohmann::json kReadOnly = [] {
  nlohmann::json info = kInfo;
  info["can_manage"] = false;
  return info;
}();

const nlohmann::json* Find(const nlohmann::json& items,
                           const std::string& id) {
  for (const auto& item : items) {
    if (item.value("id", "") == id) return &item;
  }
  return nullptr;
}

const nlohmann::json* FindMeta(const nlohmann::json& meta,
                               const std::string& label) {
  for (const auto& entry : meta) {
    if (entry.value("label", "") == label) return &entry;
  }
  return nullptr;
}

bool BodyHas(const nlohmann::json& body, const std::string& needle) {
  for (const auto& node : body) {
    const std::string text = node.value("text", "");
    if (text.find(needle) != std::string::npos) return true;
  }
  return false;
}

}  // namespace

int main() {
  // List: five entries in the fixed order, effective addresses plus the
  // manual marker, and the sync entries without a form.
  const nlohmann::json list =
      spark::service_source_ext::ListView(kInfo, "zh-cn");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "服务源") return Fail("list title");
  const auto& items = list.at("items");
  if (!items.is_array() || items.size() != 5) return Fail("list item count");
  const char* order[] = {"main", "status", "forum", "sync", "sync-now"};
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (items.at(i).value("id", "") != order[i]) {
      return Fail("list item order");
    }
  }
  const nlohmann::json* main = Find(items, "main");
  if (main == nullptr) return Fail("main item");
  if (main->value("title", "") != "主服务器") return Fail("main title");
  if (main->value("subtitle", "") != "https://spark.example（手动）") {
    return Fail("main subtitle");
  }
  const nlohmann::json* status = Find(items, "status");
  if (status == nullptr ||
      status->value("subtitle", "") != "https://status.example") {
    return Fail("status subtitle");
  }
  const nlohmann::json* sync = Find(items, "sync");
  if (sync == nullptr || sync->value("subtitle", "") !=
                             "https://example.example/services.json") {
    return Fail("sync subtitle");
  }
  const nlohmann::json* sync_now = Find(items, "sync-now");
  if (sync_now == nullptr ||
      sync_now->value("subtitle", "") != "从服务源拉取并应用地址") {
    return Fail("sync-now subtitle");
  }

  // Detail of an overridden address: the override seeds the form.
  const nlohmann::json detail =
      spark::service_source_ext::DetailView(kInfo, "main", "zh-cn", 80);
  if (detail.value("type", "") != "detail") return Fail("detail type");
  if (detail.value("item", "") != "main") return Fail("detail item");
  if (detail.value("title", "") != "主服务器") return Fail("detail title");
  const nlohmann::json& meta = detail.at("meta");
  const nlohmann::json* current = FindMeta(meta, "当前地址");
  if (current == nullptr ||
      current->value("value", "") != "https://spark.example") {
    return Fail("current meta");
  }
  const nlohmann::json* manual = FindMeta(meta, "手动值（空=自动）");
  if (manual == nullptr ||
      manual->value("value", "") != "https://custom.example") {
    return Fail("manual meta");
  }
  if (!detail.contains("form")) return Fail("detail form");
  const nlohmann::json& form = detail.at("form");
  if (form.value("action", "") != "save") return Fail("form action");
  if (form.value("item", "") != "main") return Fail("form item");
  if (!form.contains("fields") || form.at("fields").size() != 1) {
    return Fail("form fields");
  }
  const nlohmann::json& field = form.at("fields").at(0);
  if (field.value("key", "") != "value") return Fail("form key");
  if (field.value("type", "") != "text") return Fail("form type");
  if (field.value("initial", "unset") != "https://custom.example") {
    return Fail("form initial");
  }
  if (!BodyHas(detail.at("body"), "立即生效")) {
    return Fail("detail body");
  }

  // A non-overridden address starts empty and reports the effective value as
  // the automatic one.
  const nlohmann::json automatic =
      spark::service_source_ext::DetailView(kInfo, "status", "zh-cn", 80);
  const nlohmann::json* automatic_manual =
      FindMeta(automatic.at("meta"), "手动值（空=自动）");
  if (automatic_manual == nullptr ||
      automatic_manual->value("value", "") != "（自动）") {
    return Fail("automatic manual value");
  }
  const nlohmann::json* automatic_value =
      FindMeta(automatic.at("meta"), "服务源/自动值");
  if (automatic_value == nullptr ||
      automatic_value->value("value", "") != "https://status.example") {
    return Fail("automatic value");
  }
  if (automatic.at("form").at("fields").at(0).value("initial", "unset") != "") {
    return Fail("automatic form initial");
  }

  // The sync address is editable too and explains the fallback.
  const nlohmann::json sync_detail =
      spark::service_source_ext::DetailView(kInfo, "sync", "zh-cn", 80);
  if (sync_detail.value("title", "") != "服务源（services.json）") {
    return Fail("sync detail title");
  }
  if (sync_detail.at("form").value("item", "") != "sync") {
    return Fail("sync detail form");
  }
  if (!BodyHas(sync_detail.at("body"), "恢复默认")) {
    return Fail("sync detail body");
  }

  // Sync now: a text page with an empty form; TUI auto-submits it.
  const nlohmann::json sync_now_view =
      spark::service_source_ext::SyncView(kInfo, "zh-cn");
  if (sync_now_view.value("type", "") != "text") return Fail("sync type");
  if (sync_now_view.value("title", "") != "立即同步") {
    return Fail("sync title");
  }
  if (!sync_now_view.contains("form")) return Fail("sync form");
  if (sync_now_view.at("form").value("action", "") != "sync") {
    return Fail("sync form action");
  }
  if (!sync_now_view.at("form").at("fields").is_array() ||
      !sync_now_view.at("form").at("fields").empty()) {
    return Fail("sync form fields");
  }

  // A read-only host keeps the detail content but drops the form and explains
  // why, and sync now offers no button.
  const nlohmann::json read_only_detail = spark::service_source_ext::DetailView(
      kReadOnly, "forum", "zh-cn", 80);
  if (read_only_detail.contains("form")) return Fail("read-only form");
  if (!BodyHas(read_only_detail.at("body"), "只能查看")) {
    return Fail("read-only body");
  }
  const nlohmann::json read_only_sync =
      spark::service_source_ext::SyncView(kReadOnly, "zh-cn");
  if (read_only_sync.contains("form")) return Fail("read-only sync form");
  if (read_only_sync.value("text", "").find("只能查看") ==
      std::string::npos) {
    return Fail("read-only sync text");
  }

  // English titles come from the same language setting the host reports.
  const nlohmann::json english =
      spark::service_source_ext::ListView(kInfo, "en-us");
  if (english.value("title", "") != "Service source") {
    return Fail("english title");
  }
  if (Find(english.at("items"), "main")->value("subtitle", "") !=
      "https://spark.example (manual)") {
    return Fail("english manual marker");
  }

  const nlohmann::json error =
      spark::service_source_ext::ErrorView("upgrade");
  if (error.value("type", "") != "error" ||
      error.value("message", "") != "upgrade") {
    return Fail("error view");
  }

  std::printf("service-source extension tests passed\n");
  return 0;
}
