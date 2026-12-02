#pragma once

#include <string>

#include <nlohmann/json.hpp>

#include "contact/view.h"

namespace spark::contact_ext {

// The member directory lives in the same extension as the contact list: both
// pages are about people, both may offer a PGP key, and both use the one
// account token the host already holds. Turns /api/v2/{lang}/user-search.json
// and /api/v2/{lang}/user/<name>.json into view documents.
nlohmann::json LoginRequiredView(const std::string& lang);

nlohmann::json MembersListView(const nlohmann::json& payload,
                               const std::string& query, const std::string& lang);

nlohmann::json MemberDetailView(const nlohmann::json& envelope,
                                const std::string& lang);

}  // namespace spark::contact_ext
