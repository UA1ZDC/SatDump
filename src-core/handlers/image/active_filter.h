#pragma once

#include "nlohmann/json.hpp"
#include <string>
#include <utility>
#include <vector>

namespace satdump
{
    namespace handlers
    {
        struct ActiveFilter
        {
            nlohmann::json cfg;
            bool enabled = true;
            float progress = 0;
        };

        inline void to_json(nlohmann::json &j, const ActiveFilter &v)
        {
            // Plain configurations are enabled by default.
            j = v.enabled ? v.cfg : nlohmann::json::array({false, v.cfg});
        }

        inline void from_json(const nlohmann::json &j, ActiveFilter &v)
        {
            const bool wrapped = j.is_array() && j.size() == 2 && j[0].is_boolean();
            v.enabled = !wrapped || j[0].get<bool>();
            v.cfg = wrapped ? j[1] : j;
            v.progress = 0;
        }

        inline std::vector<std::pair<std::string, ActiveFilter>> readActiveFilters(const nlohmann::json &p)
        {
            if (!p.contains("filters"))
                return {};
            std::vector<std::pair<std::string, ActiveFilter>> filters = p["filters"];
            // VIIRS DNB Day stores the clipping percentile on the image.
            if (p.contains("white_balance_percentile") && p["white_balance_percentile"].is_number())
                for (auto &f : filters)
                    if (f.first == "white_balance" && (f.second.cfg.is_null() || f.second.cfg.is_object()) && !f.second.cfg.contains("white_balance_percentile"))
                        f.second.cfg["white_balance_percentile"] = p["white_balance_percentile"];
            return filters;
        }
    } // namespace handlers
} // namespace satdump
