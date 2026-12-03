#pragma once

#include <string>

#include <nlohmann/json.hpp>

#include "plugin/sdk.h"

namespace spark::manage_forum {

// The report queue is a page on top of the same forum proxy the actions use.
// It only shapes JSON: the host still owns the forum token and the origin.
nlohmann::json ReportsListView(const plugin::Host& host,
                               const std::string& lang,
                               const std::string& next);

nlohmann::json ReportDetailView(const plugin::Host& host,
                                const std::string& lang,
                                const std::string& item, int width);

// Returns a complete submit_json document. Resolving a report is destructive
// (all flags of the post are deleted), so the caller must pass the post id a
// second time as an explicit confirmation.
nlohmann::json ResolveReport(const plugin::Host& host, const std::string& lang,
                             const std::string& item,
                             const std::string& confirm);

}  // namespace spark::manage_forum
