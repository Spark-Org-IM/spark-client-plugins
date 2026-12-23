#pragma once

#include <string>

#include <nlohmann/json.hpp>

#include "home/view.h"

namespace spark::home_ext {

// Notices are site-wide announcements, so they sit in the home extension next
// to the dashboard instead of in a package of their own. Turns the banner
// (/api/v2/notices.json) into view documents.
nlohmann::json NoticesListView(const nlohmann::json& payload,
                               const std::string& lang);

nlohmann::json NoticeDetailView(const nlohmann::json& payload,
                                const std::string& id, const std::string& lang);

// The notification centre (/api/v2/notices.json?scope=center) is the signed-in
// history: broadcasts and targeted notices with read/done/snooze state and
// pagination. Writes (mark all read and per-notice state actions) are wired in
// SubmitJson; the announcement page itself stays read-only.
nlohmann::json NoticesCenterView(const nlohmann::json& payload,
                                 const std::string& lang);

nlohmann::json NoticeCenterDetailView(const nlohmann::json& payload,
                                      const std::string& id,
                                      const std::string& lang);

// Shown instead of the centre when the host has no signed-in Spark ORG token.
// The public announcement page keeps working without an account.
nlohmann::json LoginRequiredView(const std::string& lang);

}  // namespace spark::home_ext
