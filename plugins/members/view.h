#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::members_ext {

// Turns /api/v2/{lang}/user-search.json and /api/v2/{lang}/user/<name>.json
// into view documents. The endpoints are gated: search needs a signed-in
// account, a profile follows the site's visibility rules. Pure JSON in and
// out, so it is unit-tested without a host.
nlohmann::json ErrorView(const std::string& message);
nlohmann::json LoginRequiredView(const std::string& lang);

nlohmann::json ListView(const nlohmann::json& payload,
                        const std::string& query, const std::string& lang);

nlohmann::json DetailView(const nlohmann::json& envelope,
                          const std::string& lang);

}  // namespace spark::members_ext
