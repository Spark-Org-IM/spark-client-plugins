#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::news_ext {

// Turns /api/v2/{lang}/news*.json into view documents. Pure JSON in and out;
// HTML in `desc` is flattened to plain text here so every frontend shows the
// same body.
nlohmann::json ErrorView(const std::string& message);
// `query` is the current search text and is echoed back in the list's input
// node, so the frontend can send the next value as params.q.
nlohmann::json ListView(const nlohmann::json& page, const std::string& lang,
                        const std::string& query);
nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width);

}  // namespace spark::news_ext
