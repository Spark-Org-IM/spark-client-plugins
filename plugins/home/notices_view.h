#pragma once

#include <string>

#include <nlohmann/json.hpp>

#include "home/view.h"

namespace spark::home_ext {

// Notices are site-wide announcements, so they sit in the home extension next
// to the dashboard instead of in a package of their own. Turns
// /api/v2/notices.json into view documents.
nlohmann::json NoticesListView(const nlohmann::json& payload,
                               const std::string& lang);

nlohmann::json NoticeDetailView(const nlohmann::json& payload,
                                const std::string& id, const std::string& lang);

}  // namespace spark::home_ext
