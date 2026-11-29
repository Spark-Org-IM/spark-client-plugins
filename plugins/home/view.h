#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::home_ext {

// Composes the home page from the public site info, the pinned news picks and
// the latest news list. Pure JSON in and out.
nlohmann::json ErrorView(const std::string& message);
nlohmann::json HomeView(const nlohmann::json& site, const nlohmann::json& picks,
                        const nlohmann::json& latest, const std::string& lang);
nlohmann::json DetailView(const std::string& slug, const nlohmann::json& news,
                          const std::string& lang, int width);

}  // namespace spark::home_ext
