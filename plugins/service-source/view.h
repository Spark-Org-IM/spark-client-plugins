#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::service_source_ext {

// Renders the service-source page from the host's instance_info() document.
// Everything here is pure JSON in, JSON out so it can be unit-tested without a
// host. The document shape lives in plugin/api.h (instance_info):
//   {"can_manage":true,"main":"...","status":"...","forum":"...",
//    "sync":"...","overrides":{"main":"...","status":"","forum":""}}
//
// `lang` is the language code from the host settings; `width` is the frontend's
// suggested wrapping width in columns.

nlohmann::json ErrorView(const std::string& message);

// The list of addresses plus the "sync now" entry.
nlohmann::json ListView(const nlohmann::json& info, const std::string& lang);

// Detail page for one of main / status / forum / sync. When the host says it
// cannot manage the addresses the page is read-only (no form).
nlohmann::json DetailView(const nlohmann::json& info, const std::string& item,
                          const std::string& lang, int width);

// The "sync now" text page. It carries a zero-field form while the host can
// manage the addresses, so TUI submits it directly and GTK/Qt show a dialog.
nlohmann::json SyncView(const nlohmann::json& info, const std::string& lang);

}  // namespace spark::service_source_ext
