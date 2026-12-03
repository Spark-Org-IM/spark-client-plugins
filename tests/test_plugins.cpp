#include <dlfcn.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "plugin/api.h"

namespace {

using nlohmann::json;

int Fail(const std::string& message) {
  std::fprintf(stderr, "plugin test failed: %s\n", message.c_str());
  return 1;
}

struct Module {
  void* handle = nullptr;
  const spark_plugin_api* api = nullptr;
  spark_plugin* instance = nullptr;

  ~Module() {
    if (api != nullptr && instance != nullptr) api->destroy(instance);
    if (handle != nullptr) dlclose(handle);
  }
};

bool Load(const char* path, Module& module) {
  module.handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  if (module.handle == nullptr) return false;

  void* symbol = dlsym(module.handle, "spark_plugin_entry");
  if (symbol == nullptr) return false;
  spark_plugin_entry_fn entry = nullptr;
  static_assert(sizeof(entry) == sizeof(symbol));
  std::memcpy(&entry, &symbol, sizeof(entry));

  // A module built for another ABI must refuse to initialize.
  if (entry(SPARK_PLUGIN_ABI_VERSION + 1) != nullptr) return false;
  module.api = entry(SPARK_PLUGIN_ABI_VERSION);
  if (module.api == nullptr) return false;
  if (module.api->abi_version != SPARK_PLUGIN_ABI_VERSION) return false;

  module.instance = module.api->create(nullptr);
  return module.instance != nullptr;
}

json TakeJson(const spark_plugin_api* api, char* raw) {
  if (raw == nullptr) return json();
  const std::string text(raw);
  api->free_string(raw);
  return json::parse(text, nullptr, false);
}

bool HasAction(const json& actions, const std::string& id, int* fields) {
  for (const auto& action : actions) {
    if (!action.is_object() || action.value("id", std::string{}) != id) {
      continue;
    }
    if (fields != nullptr && action.contains("fields") &&
        action.at("fields").is_array()) {
      *fields = static_cast<int>(action.at("fields").size());
    }
    return true;
  }
  return false;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <manage-news.so> <manage-forum.so>\n",
                 argv[0]);
    return 2;
  }

  struct Expectation {
    const char* path;
    const char* id;
    const char* name;
    std::vector<std::string> actions;
  };
  const std::vector<Expectation> expectations = {
      {argv[1],
       "manage-news",
       "新闻管理",
       {"save-news", "delete-news", "batch-news", "home-add", "home-remove",
        "home-reorder"}},
      {argv[2],
       "manage-forum",
       "论坛管理",
       {"create-discussion", "reply-discussion", "update-discussion",
        "delete-discussion"}},
  };

  for (const Expectation& expected : expectations) {
    Module module;
    if (!Load(expected.path, module)) {
      return Fail(std::string("cannot load ") + expected.path);
    }

    const json info = TakeJson(module.api, module.api->info_json(module.instance));
    if (!info.is_object()) return Fail("metadata is not a JSON object");
    if (info.value("id", std::string{}) != expected.id) {
      return Fail(std::string("unexpected plugin id in ") + expected.path);
    }
    if (info.value("name", std::string{}) != expected.name) {
      return Fail(std::string("unexpected plugin name in ") + expected.path);
    }
    if (!info.contains("version")) return Fail("metadata has no version");

    const json actions =
        TakeJson(module.api, module.api->actions_json(module.instance));
    if (!actions.is_array()) return Fail("actions are not a JSON array");
    if (actions.size() != expected.actions.size()) {
      return Fail(std::string("unexpected action count in ") + expected.path);
    }
    for (const std::string& id : expected.actions) {
      if (!HasAction(actions, id, nullptr)) {
        return Fail(std::string("missing action ") + id);
      }
    }

    // Unknown actions and malformed input are reported, never executed.
    const json unknown = TakeJson(
        module.api,
        module.api->run_json(module.instance, "no-such-action", "{}"));
    if (!unknown.is_object() || unknown.value("ok", true)) {
      return Fail("unknown action unexpectedly succeeded");
    }
    const json malformed = TakeJson(
        module.api,
        module.api->run_json(module.instance, expected.actions.front().c_str(),
                                "{"));
    if (!malformed.is_object() || malformed.value("ok", true)) {
      return Fail("malformed input unexpectedly succeeded");
    }
  }

  // manage-news exposes field metadata for its save action.
  {
    Module module;
    if (!Load(argv[1], module)) return Fail("cannot reload manage-news");
    const json actions =
        TakeJson(module.api, module.api->actions_json(module.instance));
    int fields = 0;
    if (!HasAction(actions, "save-news", &fields) || fields != 3) {
      return Fail("save-news must declare slug, body and version");
    }
    if (!HasAction(actions, "delete-news", &fields) || fields != 3) {
      return Fail("delete-news must declare slug, confirmation and version");
    }
    if (!HasAction(actions, "batch-news", &fields) || fields != 2) {
      return Fail("batch-news must declare operations and confirmation");
    }
    if (!HasAction(actions, "home-reorder", &fields) || fields != 1) {
      return Fail("home-reorder must declare the picks field");
    }

    const auto run = [&](const char* action, const char* input) {
      return TakeJson(module.api,
                      module.api->run_json(module.instance, action, input));
    };

    // Destructive actions refuse to run without an exact confirmation.
    const json delete_missing = run("delete-news", R"({"slug":"hello"})");
    if (!delete_missing.is_object() || delete_missing.value("ok", true)) {
      return Fail("delete-news ran without a confirmation");
    }
    const json delete_wrong =
        run("delete-news", R"({"slug":"hello","confirm":"other"})");
    if (!delete_wrong.is_object() || delete_wrong.value("ok", true)) {
      return Fail("delete-news accepted a mismatched confirmation");
    }
    const json batch_missing =
        run("batch-news",
            R"({"operations":"[{\"op\":\"delete\",\"slug\":\"hello\"}]"})");
    if (!batch_missing.is_object() || batch_missing.value("ok", true)) {
      return Fail("batch-news ran without a confirmation");
    }

    // The optional If-Match version is validated before touching the server.
    const json bad_version =
        run("save-news", R"({"slug":"hello","json":"{}","version":"v3"})");
    if (!bad_version.is_object() || bad_version.value("ok", true)) {
      return Fail("save-news accepted a non-numeric version");
    }
    const json bad_star_version = run(
        "delete-news", R"({"slug":"hello","confirm":"hello","version":"1 2"})");
    if (!bad_star_version.is_object() || bad_star_version.value("ok", true)) {
      return Fail("delete-news accepted a malformed version");
    }

    // Batch and reorder validate their input before touching the server.
    const json batch_empty =
        run("batch-news", R"({"operations":"[]","confirm":"BATCH"})");
    if (!batch_empty.is_object() || batch_empty.value("ok", true)) {
      return Fail("batch-news accepted an empty operation list");
    }
    const json batch_bad_slug = run(
        "batch-news",
        R"({"operations":"[{\"op\":\"delete\",\"slug\":\"Hello\"}]","confirm":"BATCH"})");
    if (!batch_bad_slug.is_object() || batch_bad_slug.value("ok", true)) {
      return Fail("batch-news accepted an invalid slug");
    }
    const json reorder_empty = run("home-reorder", R"({"picks":""})");
    if (!reorder_empty.is_object() || reorder_empty.value("ok", true)) {
      return Fail("home-reorder accepted an empty order");
    }
    const json reorder_duplicate = run("home-reorder", R"({"picks":"a,b,a"})");
    if (!reorder_duplicate.is_object() ||
        reorder_duplicate.value("ok", true)) {
      return Fail("home-reorder accepted duplicate slugs");
    }
  }

  // manage-forum also contributes the report queue page. Invalid page
  // parameters must be reported instead of reaching the forum.
  {
    Module module;
    if (!Load(argv[2], module)) return Fail("cannot reload manage-forum");
    if (module.api->pages_json == nullptr ||
        module.api->view_json == nullptr) {
      return Fail("manage-forum does not expose pages");
    }
    const json pages =
        TakeJson(module.api, module.api->pages_json(module.instance));
    if (!pages.is_array() || pages.size() != 1) {
      return Fail("manage-forum must declare exactly one page");
    }
    if (pages.front().value("id", std::string{}) != "reports") {
      return Fail("manage-forum page id is not reports");
    }
    const json invalid = TakeJson(
        module.api, module.api->view_json(module.instance, "{"));
    if (!invalid.is_object() ||
        invalid.value("type", std::string{}) != "error") {
      return Fail("invalid page parameters must return an error view");
    }
  }

  std::printf("plugin tests passed\n");
  return 0;
}
