#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::notices_ext {

// Turns /api/v2/notices.json into view documents. Notices are site-wide
// banners (title/body/level/link), so the list is the announcement board and
// the detail shows the full text. Pure JSON in and out, unit-tested without a
// host.
nlohmann::json ErrorView(const std::string& message);
nlohmann::json ListView(const nlohmann::json& payload, const std::string& lang);
nlohmann::json DetailView(const nlohmann::json& payload, const std::string& id,
                          const std::string& lang);

}  // namespace spark::notices_ext
