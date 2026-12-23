#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace spark::account_ext {

// The account extension renders the signed-in user's SELF-SERVICE pages:
// profile fields, two-factor state, recovery codes and personal tokens. Every
// document below is plain JSON in / out, so the shaping is unit-tested without
// a host; plugin.cpp owns the HTTP calls and the form dispatch.

nlohmann::json ErrorView(const std::string& message);

// `me` is /api/v2/me.json (an envelope `{"user": {...}}` or a bare user).
nlohmann::json ProfileView(const nlohmann::json& me, const std::string& lang,
                           const std::string& message = {});

// The security page is a small menu: status, authenticator, recovery codes
// and the login-time switch each open a detail with their own form.
nlohmann::json SecurityView(const nlohmann::json& me, const std::string& lang);
// `sudo` is GET /api/v2/me/sudo.json?need=… (state for the gated action).
nlohmann::json SecurityDetailView(const nlohmann::json& me,
                                  const std::string& item,
                                  const std::string& lang,
                                  const std::string& message = {},
                                  const nlohmann::json& sudo =
                                      nlohmann::json::object());

// POST /api/v2/me/totp/start → secret + otpauth URL + "enter code" form.
// `sudo` lets the confirm step carry a factor if the elevation expired.
nlohmann::json TotpSetupView(const nlohmann::json& payload,
                             const std::string& lang,
                             const nlohmann::json& sudo =
                                 nlohmann::json::object());

// One-time codes (recovery codes after enabling / regenerating). The string
// lives in `secret_text`, which frontends show once and never log.
nlohmann::json CodesView(const nlohmann::json& payload,
                         const std::string& lang);

nlohmann::json TokensView(const nlohmann::json& payload,
                          const std::string& lang,
                          const std::string& message = {},
                          const nlohmann::json& sudo =
                              nlohmann::json::object());
nlohmann::json TokenDetailView(const nlohmann::json& token,
                               const std::string& lang,
                               const nlohmann::json& sudo = nlohmann::json::object(),
                               long long now = 0);
nlohmann::json TokenCreatedView(const std::string& plaintext,
                                const std::string& lang);

// Phone approvals (server 0.18): pending browser requests for the signed-in
// account's App side. The list payload is GET /api/v2/me/approvals.json.
nlohmann::json ApprovalsView(const nlohmann::json& payload,
                             const std::string& lang,
                             const std::string& message = {});
nlohmann::json ApprovalDetailView(const nlohmann::json& approval,
                                  const std::string& lang,
                                  const std::string& message = {});

// Webhooks (/api/v2/me/hooks.json): inbound hooks receive pushes from
// scripts/phones, outbound hooks forward notices to an HTTP endpoint. The
// credential (inbound token / outbound signing secret) is returned once by
// the create call and rendered in `secret_text`.
nlohmann::json HooksView(const nlohmann::json& payload,
                         const std::string& lang,
                         const std::string& message = {});
nlohmann::json HookDetailView(const nlohmann::json& hook,
                              const std::string& lang,
                              const std::string& message = {});
nlohmann::json HookCreatedView(const nlohmann::json& payload,
                               const std::string& lang);

// Shared helpers (also used by plugin.cpp and the unit test).

// /api/v2/me.json may wrap the user in `{"user": {...}}`; return the inner
// object, or the document itself when it is already a bare user.
const nlohmann::json* UnwrapUser(const nlohmann::json& me);

// Form values are strings on the ABI; bool fields arrive as "true"/"false".
bool FormBool(const nlohmann::json& values, const char* key, bool fallback);
std::string BoolText(bool value);

// Finds one token by id in a /me/tokens.json document; null when absent.
const nlohmann::json* FindToken(const nlohmann::json& payload,
                                const std::string& id);

// Finds one pending approval by id in /me/approvals.json; null when absent.
const nlohmann::json* FindApproval(const nlohmann::json& payload,
                                   const std::string& id);

// Finds one webhook by id in /me/hooks.json; null when absent.
const nlohmann::json* FindHook(const nlohmann::json& payload,
                               const std::string& id);

// Only positive numeric ids may be interpolated into request paths.
bool IsNumericId(const std::string& id);

// Normalizes a 2-hex consent code (case/whitespace insensitive); empty when
// the input is not a valid code.
std::string NormalizeApprovalCode(const std::string& code);

// Builds the partial `visibility` object for POST /api/v2/me from the profile
// form values by diffing against the current user's visibility. Missing form
// fields are ignored, and unchanged keys are omitted.
nlohmann::json VisibilityChanges(const nlohmann::json& me,
                                 const nlohmann::json& values);

// "recovery_codes" / "codes" (array or whitespace-separated string), joined
// one per line. Used for both TOTP enable and recovery regeneration.
std::string RecoveryCodes(const nlohmann::json& payload);

}  // namespace spark::account_ext
