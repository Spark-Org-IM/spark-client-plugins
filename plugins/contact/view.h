#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::contact_ext {

// Turns /api/v2/{lang}/contact*.json into view documents. Pure JSON in and
// out, so it is unit-tested without a host.
nlohmann::json ErrorView(const std::string& message);
nlohmann::json ListView(const nlohmann::json& page, const std::string& lang);
nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width);

}  // namespace spark::contact_ext
