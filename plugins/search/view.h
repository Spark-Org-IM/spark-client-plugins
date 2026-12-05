#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::search_ext {

// Renders /api/v2/{lang}/search.json. Results are flattened into one list
// (news, contact, platform) and each item id is "kind:slug", so opening a
// result can dispatch to the matching detail renderer. The kind becomes the
// row badge; the snippet (when the request asked for one) becomes the subtitle.
nlohmann::json ErrorView(const std::string& message);
nlohmann::json ListView(const nlohmann::json& page, const std::string& lang,
                        const std::string& query);
nlohmann::json DetailView(const std::string& kind, const nlohmann::json& item,
                          const std::string& lang, int width,
                          const std::string& base_url = {});

}  // namespace spark::search_ext
