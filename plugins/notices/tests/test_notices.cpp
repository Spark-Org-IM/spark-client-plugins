#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "notices/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "notices test failed: %s\n", message);
  return 1;
}

const nlohmann::json kPayload = nlohmann::json::parse(R"({
  "notices": [
    {"id": 2, "title": "测试中", "body": "等等", "level": "success",
     "link": "", "target": "all"},
    {"id": 1, "title": "维护公告", "body": "今晚\n22:00 维护",
     "level": "warning", "link": "https://status.example.org/"}
  ]})");

}  // namespace

int main() {
  const nlohmann::json list =
      spark::notices_ext::ListView(kPayload, "zh-cn");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "通知") return Fail("list title");
  if (list.at("items").size() != 2) return Fail("list items");

  const auto& first = list.at("items").at(0);
  if (first.value("id", "") != "notice:2") return Fail("item id");
  if (first.value("badge", "") != "成功") return Fail("item badge");

  const auto& second = list.at("items").at(1);
  if (second.value("subtitle", "").find('\n') != std::string::npos) {
    return Fail("subtitle must be one line");
  }
  if (second.value("url", "") != "https://status.example.org/") {
    return Fail("item url");
  }

  const nlohmann::json detail =
      spark::notices_ext::DetailView(kPayload, "1", "zh-cn");
  if (detail.value("type", "") != "text") return Fail("detail type");
  if (detail.value("title", "") != "维护公告") return Fail("detail title");
  const std::string text = detail.value("text", "");
  if (text.find("22:00") == std::string::npos) return Fail("detail body");
  if (text.find("https://status.example.org/") == std::string::npos) {
    return Fail("detail link");
  }

  if (spark::notices_ext::DetailView(kPayload, "9", "zh-cn")
          .value("type", "") != "error") {
    return Fail("missing notice");
  }

  if (spark::notices_ext::ErrorView("boom").value("type", "") != "error") {
    return Fail("error view");
  }

  const nlohmann::json english =
      spark::notices_ext::ListView(kPayload, "en-us");
  if (english.value("title", "") != "Notices") return Fail("en-us title");
  std::printf("notices view tests passed\n");
  return 0;
}
