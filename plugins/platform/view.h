#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::platform_ext {

// Renders the API documents of /api/v2/{lang}/platform*.json as view
// documents (list / detail / error). Everything here is pure JSON in, JSON
// out so it can be unit-tested without a host.

nlohmann::json ErrorView(const std::string& message);
// `query` is the current search term; it is echoed in the list's input node so
// the frontend shows what was typed.
nlohmann::json ListView(const nlohmann::json& page, const std::string& lang,
                        const std::string& query);
nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width);

}  // namespace spark::platform_ext
