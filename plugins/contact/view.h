#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::contact_ext {

// Turns /api/v2/{lang}/contact*.json into view documents. Pure JSON in and
// out, so it is unit-tested without a host.
nlohmann::json ErrorView(const std::string& message);
nlohmann::json ListView(const nlohmann::json& page, const std::string& lang,
                        const std::string& query = {});
nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width, const std::string& base_url = {});

// /api/v2/{lang}/search.json groups its hits by kind. The contact page asks
// for kind=contact and unwraps that group into the contact index shape, so
// ListView can render both sources.
nlohmann::json SearchPage(const nlohmann::json& payload);

}  // namespace spark::contact_ext
