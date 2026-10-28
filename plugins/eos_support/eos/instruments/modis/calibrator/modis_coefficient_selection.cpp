#include "modis_calibrator.h"
#include "core/resources.h"
#include "nlohmann/json_utils.h"
#include <algorithm>
#include <cmath>

namespace eos { namespace modis { namespace precompute {
// TAI93 is elapsed TAI seconds since 1993-01-01 UTC (TAI-UTC was 27 s).
// Effective UTC instants of all subsequent leap seconds through 2026-10-28.
double unix_to_tai93(double utc)
{
    if (!std::isfinite(utc) || utc < 725846400.)
        throw std::runtime_error("MODIS LUT: missing/invalid observation timestamp");
    const double leaps[] = {741484800.,773020800.,820454400.,867715200.,915148800.,
                           1136073600.,1230768000.,1341100800.,1435708800.,1483228800.};
    return utc - 725846400. + std::count_if(std::begin(leaps),std::end(leaps),[&](double t){return utc>=t;});
}

nlohmann::json select_emissive_coefficients(nlohmann::json raw, bool aqua, double utc)
{
    using json=nlohmann::json;
    if (raw.at("A0").size()==960 && raw.at("A2").size()==960)
        return raw; // Explicit constant or already-selected, self-contained LUT.
    json table;
    if (raw.contains("temporal_coefficients"))
        table=raw.at("temporal_coefficients");
    else
    {
        if (!aqua) throw std::runtime_error("MODIS LUT: temporal metadata missing for Terra");
        table=loadJsonFile(resources::getResourcePath("calibration/modis_aqua_temporal_coefficients.json"));
        // The old CBOR exporter discarded SDS attributes. Only repair a known
        // prefix of the official table, with unchanged physical companion LUTs.
        for (const auto &item:table.at("compatible_constants").items())
            if (raw.at(item.key()) != item.value())
                throw std::runtime_error("MODIS LUT: incompatible legacy calibration: "+item.key());
        for (const char *key:{"A0","A2"})
        {
            const auto &old=raw.at(key), &full=table.at(key).at("values");
            if (!old.is_array() || old.empty() || old.size()%960 || old.size()>full.size())
                throw std::runtime_error("MODIS LUT: unrecognized legacy coefficient dimensions");
            for(size_t i=0;i<old.size();++i)
                if(old.at(i)!=full.at(i))
                    throw std::runtime_error("MODIS LUT: legacy values do not match official history");
        }
    }
    const double tai=unix_to_tai93(utc);
    json provenance={{"source",table.at("source")},{"observation_unix",utc},{"observation_tai93",tai}};
    for (const char *key:{"A0","A2"})
    {
        const auto &entry=table.at(key), &times=entry.at("times_tai93"), &values=entry.at("values");
        if(entry.at("algorithm")!=1 || !times.is_array() || times.empty() ||
           !values.is_array() || values.size()!=times.size()*960)
            throw std::runtime_error("MODIS LUT: invalid step-function metadata");
        double previous=-std::numeric_limits<double>::infinity();
        int selected=-1;
        for(size_t i=0;i<times.size();++i)
        {
            if(!times.at(i).is_number()) throw std::runtime_error("MODIS LUT: nonnumeric epoch");
            double t=times.at(i).get<double>();
            if(!std::isfinite(t) || t<=previous) throw std::runtime_error("MODIS LUT: non-increasing epochs");
            if(t<=tai) selected=int(i);
            previous=t;
        }
        if(selected<0) throw std::runtime_error("MODIS LUT: observation predates coefficient coverage");
        raw[key]=json::array();
        for(size_t i=selected*960;i<(selected+1)*960;++i)
        {
            const auto &v=values.at(i);
            if(!v.is_number() || !std::isfinite(v.get<float>())) throw std::runtime_error("MODIS LUT: invalid coefficient");
            raw[key].push_back(v);
        }
        provenance[key]={{"index",selected},{"effective_tai93",times.at(selected)},{"epochs",times.size()}};
    }
    raw.erase("temporal_coefficients");
    raw["selection_provenance"]=provenance;
    return raw;
}
}}}
