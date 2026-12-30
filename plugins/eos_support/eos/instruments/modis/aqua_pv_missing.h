#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>
#include <nlohmann/json.hpp>
#include <zlib.h>

namespace eos::modis
{
    // B27..30 crosstalk correction needs all ten detectors at shifted frames, including
    // those discarded by the standard bow-tie remap. Keep only the complement of the LUT.
    template <class ReadBand>
    nlohmann::json save_pv_missing(const std::filesystem::path &dir, const std::vector<std::vector<int>> &lut, ReadBand read_band)
    {
        constexpr size_t width = 1354, detectors = 10;
        if (lut.size() != width)
            throw std::runtime_error("invalid PV width");
        std::vector<size_t> missing;
        for (size_t d = 0; d < detectors; ++d)
            for (size_t x = 0; x < width; ++x)
            {
                if (lut[x].size() != detectors)
                    throw std::runtime_error("invalid PV height");
                bool found = false;
                for (int p : lut[x])
                {
                    if (p < 0 || p >= int(detectors))
                        throw std::runtime_error("invalid PV detector");
                    found |= p == int(d);
                }
                if (!found)
                    missing.push_back(d * width + x);
            }
        if (missing.empty())
            throw std::runtime_error("no PV samples omitted");
        const auto name = "aqua-pv-v1.bin";
        const auto tmp = dir / "aqua-pv-v1.bin.part";
        const auto dst = dir / name;
        if (std::filesystem::exists(tmp) || std::filesystem::exists(dst))
            throw std::runtime_error("PV sidecar already present");
        nlohmann::json info = {{"version", 1}, {"file", name}, {"per_scan", missing.size()},
                               {"width", width}, {"bands", {27, 28, 29, 30}}};
        size_t rows = 0;
        std::vector<uint8_t> le(2 * detectors * width), extra(2 * missing.size());
        try
        {
            std::ofstream out;
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out.open(tmp, std::ios::binary);
            for (int b = 27; b <= 30; ++b)
            {
                auto img = read_band(b);
                if (img.depth() != 16 || img.channels() != 1 || img.width() != width || !img.height() ||
                    img.height() % detectors || (rows && rows != img.height()))
                    throw std::runtime_error("invalid PV image");
                rows = img.height();
                auto p = static_cast<const uint16_t *>(img.raw_data());
                uLong crc = crc32(0, Z_NULL, 0);
                for (size_t y = 0; y < rows; y += detectors, p += width * detectors)
                {
                    for (size_t i = 0; i < width * detectors; ++i)
                    {
                        if (p[i] & 15)
                            throw std::runtime_error("invalid PV packing");
                        le[2 * i] = uint8_t(p[i]);
                        le[2 * i + 1] = uint8_t(p[i] >> 8);
                    }
                    crc = crc32(crc, le.data(), le.size());
                    for (size_t i = 0; i < missing.size(); ++i)
                    {
                        extra[2 * i] = le[2 * missing[i]];
                        extra[2 * i + 1] = le[2 * missing[i] + 1];
                    }
                    out.write(reinterpret_cast<const char *>(extra.data()), extra.size());
                }
                info["native_crc32"].push_back(crc);
            }
            out.close();
            info["rows"] = rows;
            std::filesystem::rename(tmp, dst);
            return info;
        }
        catch (...)
        {
            std::error_code ec;
            std::filesystem::remove(tmp, ec);
            throw;
        }
    }
}
