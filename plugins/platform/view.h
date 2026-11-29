#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::platform_ext {

// Renders the API documents of /api/v2/{lang}/platform*.json as view
// documents (list / detail / error). Everything here is pure JSON in, JSON
// out so it can be unit-tested without a host.

nlohmann::json ErrorView(const std::string& message);
nlohmann::json ListView(const nlohmann::json& page, const std::string& lang);
nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width);

}  // namespace spark::platform_ext
