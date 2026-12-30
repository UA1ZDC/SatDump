#pragma once

/*
 * Two-point calibration of the MERSI-2 / MERSI-LL 250 m thermal bands from the
 * on-board space view (SV) and blackbody (BB) carried in every head frame.
 *
 *   T_bb   = mean of 7 thermistors, T = c0 + c1 U + c2 U^2 + c3 U^3, U = DN/(65535-DN)
 *            (curve form and FY-3D coefficients from no-mersi, M. Raspaud,
 *             Apache-2.0, fitted to the NSMC BBPrtRealTempSheet tables)
 *   L_bb   = B(v, A*T_bb + B)                       band-equivalent temperature
 *   L      = L_bb / (DN_bb - DN_sv) * (DN - DN_sv)  per scan, detector, mirror side
 *   L     <- p0 + p1 L + p2 L^2                     optional post-linear term (identity by default)
 *   T      = (T_mono(L, v) - B) / A                 returned as B(v, T) so that SatDump's
 *                                                   monochromatic inversion yields T
 *
 * SV and BB are running medians over +-half_window scans of the same mirror side;
 * T_bb is a running mean over +-tbb_half_window scans.
 */

#include "common/calibration.h"
#include "nlohmann/json.hpp"
#include "products/image/calibration_units.h"
#include "products/image/image_calibrator.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace fengyun3
{
    namespace mersi
    {
        class MERSICalibrator : public satdump::products::ImageCalibrator
        {
        private:
            struct Band
            {
                int ndet = 40;
                double wavenumber = 0, tbb_a = 1, tbb_b = 0;
                double post[3] = {0, 1, 0};
                std::vector<float> sv;   // [entry][det]
                std::vector<float> gain; // [entry][det]
            };

            std::map<int, Band> bands;     // keyed by abs_index
            std::vector<int> block_entry;  // image row block -> calibration entry
            int row_block_offset = 1;
            bool valid = false;

            static double planck(double v, double t) { return temperature_to_radiance(t, v); }
            static double inv_planck(double v, double l) { return radiance_to_temperature(l, v); }

        public:
            MERSICalibrator(satdump::products::ImageProduct *p, nlohmann::json c) : satdump::products::ImageCalibrator(p, c)
            {
                try
                {
                    auto &scans = d_cfg["scans"];
                    int n = scans.size();
                    if (n < 3)
                        return;
                    row_block_offset = d_cfg.value("row_block_offset", 1);
                    int hw = d_cfg.value("half_window", 10);
                    int thw = d_cfg.value("tbb_half_window", 20);
                    auto cvd = d_cfg["prt_cvd"].get<std::vector<std::vector<double>>>();
                    auto ir = d_cfg["ir_channels"];

                    // Blackbody temperature per entry, then running mean
                    std::vector<double> tbb(n, NAN), tbbs(n, NAN);
                    std::vector<int> side(n), seg(n);
                    for (int e = 0; e < n; e++)
                    {
                        side[e] = scans[e]["side"].get<int>();
                        seg[e] = scans[e]["seg"].get<int>();
                        auto prt = scans[e]["prt"].get<std::vector<double>>();
                        double s = 0;
                        int k = 0;
                        for (size_t i = 0; i < prt.size() && i < cvd.size(); i++)
                        {
                            double u = prt[i] / (65535.0 - prt[i]);
                            double t = cvd[i][0] + cvd[i][1] * u + cvd[i][2] * u * u + cvd[i][3] * u * u * u;
                            if (t > 200 && t < 350)
                                s += t, k++;
                        }
                        if (k >= 4)
                            tbb[e] = s / k;
                    }
                    for (int e = 0; e < n; e++)
                    {
                        double s = 0;
                        int k = 0;
                        for (int j = std::max(0, e - thw); j <= std::min(n - 1, e + thw); j++)
                            if (!std::isnan(tbb[j]))
                                s += tbb[j], k++;
                        tbbs[e] = k ? s / k : NAN;
                    }

                    // Pre-extract raw per-entry SV/BB medians: [entry][channel*40 + det]
                    std::vector<std::vector<float>> rsv(n), rbb(n);
                    for (int e = 0; e < n; e++)
                    {
                        rsv[e] = scans[e]["sv"].get<std::vector<float>>();
                        rbb[e] = scans[e]["bb"].get<std::vector<float>>();
                    }

                    for (size_t ci = 0; ci < ir.size(); ci++)
                    {
                        Band b;
                        int abs_index = ir[ci]["abs_index"].get<int>();
                        b.wavenumber = ir[ci]["wavenumber"].get<double>();
                        b.tbb_a = ir[ci].value("tbb_a", 1.0);
                        b.tbb_b = ir[ci].value("tbb_b", 0.0);
                        if (ir[ci].contains("post_linear"))
                            for (int i = 0; i < 3; i++)
                                b.post[i] = ir[ci]["post_linear"][i].get<double>();
                        int nd = b.ndet;
                        b.sv.assign(n * nd, NAN);
                        b.gain.assign(n * nd, NAN);

                        std::vector<float> win;
                        for (int e = 0; e < n; e++)
                        {
                            if (std::isnan(tbbs[e]))
                                continue;
                            double lbb = planck(b.wavenumber, b.tbb_a * tbbs[e] + b.tbb_b);
                            for (int d = 0; d < nd; d++)
                            {
                                size_t k = ci * nd + d;
                                auto med = [&](std::vector<std::vector<float>> &src) -> double
                                {
                                    win.clear();
                                    for (int j = std::max(0, e - 2 * hw); j <= std::min(n - 1, e + 2 * hw); j++)
                                        if (side[j] == side[e] && k < src[j].size() && src[j][k] > 0)
                                            win.push_back(src[j][k]);
                                    if (win.empty())
                                        return NAN;
                                    std::nth_element(win.begin(), win.begin() + win.size() / 2, win.end());
                                    return win[win.size() / 2];
                                };
                                double sv = med(rsv), bb = med(rbb);
                                if (std::isnan(sv) || std::isnan(bb) || bb - sv < 50)
                                    continue;
                                b.sv[e * nd + d] = sv;
                                b.gain[e * nd + d] = lbb / (bb - sv);
                            }
                        }
                        bands[abs_index] = b;
                    }

                    // Image row block -> nearest entry
                    int maxblk = 0;
                    for (int e = 0; e < n; e++)
                        maxblk = std::max(maxblk, seg[e] + row_block_offset);
                    block_entry.assign(maxblk + 2, -1);
                    for (int e = 0; e < n; e++)
                        block_entry[seg[e] + row_block_offset] = e;
                    int last = -1;
                    for (size_t i = 0; i < block_entry.size(); i++)
                        if (block_entry[i] >= 0)
                            last = block_entry[i];
                        else
                            block_entry[i] = last;
                    int first = -1;
                    for (int i = block_entry.size() - 1; i >= 0; i--)
                        if (block_entry[i] >= 0)
                            first = block_entry[i];
                        else
                            block_entry[i] = first;
                    valid = !bands.empty();
                }
                catch (std::exception &)
                {
                    valid = false;
                }
            }

            double compute(int abs_idx, int /*x*/, int y, uint32_t val)
            {
                if (!valid || val == 0)
                    return CALIBRATION_INVALID_VALUE;
                auto it = bands.find(abs_idx);
                if (it == bands.end())
                    return CALIBRATION_INVALID_VALUE;
                Band &b = it->second;
                int blk = y / b.ndet;
                if (blk < 0)
                    return CALIBRATION_INVALID_VALUE;
                if (blk >= (int)block_entry.size())
                    blk = block_entry.size() - 1;
                int e = block_entry[blk];
                if (e < 0)
                    return CALIBRATION_INVALID_VALUE;
                int d = y % b.ndet;
                float g = b.gain[e * b.ndet + d], sv = b.sv[e * b.ndet + d];
                if (std::isnan(g))
                    return CALIBRATION_INVALID_VALUE;
                double l = g * (double(val) - sv);
                l = b.post[0] + b.post[1] * l + b.post[2] * l * l;
                if (!(l > 0.01))
                    return CALIBRATION_INVALID_VALUE;
                double t = (inv_planck(b.wavenumber, l) - b.tbb_b) / b.tbb_a;
                return planck(b.wavenumber, t);
            }
        };
    } // namespace mersi
} // namespace fengyun3
