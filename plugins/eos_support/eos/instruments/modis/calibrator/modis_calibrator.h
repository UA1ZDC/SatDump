#pragma once
#include <cmath>
#include <memory>
#include <stdexcept>

#include "products/image/image_calibrator.h"
#include "modis_emiss_table.h"
// #include "modis_reflec_table.h"

namespace eos
{
    namespace modis
    {
        // Values to hold per MODIS scan, for all channels
        struct ValsPerScan
        {
            // General
            bool MS = false;
            bool valid = false;

            // Emissive
            int emissive_DN_SVs[160] = {0};
            int emissive_DN_BBs[160] = {0};

            double emissive_a0[160] = {0.0};
            double emissive_a2[160] = {0.0};
            double emissive_b1[160] = {0.0};
            float emissive_Planck_mir[160] = {0.0f};

            // Temperature
            double T_bb = 0.0;
            double T_mir = 0.0;
            double T_cav = 0.0;
            double T_ins = 0.0;
            double fp_temps[4] = {0};

            NLOHMANN_DEFINE_TYPE_INTRUSIVE(ValsPerScan,
                                           MS, valid,
                                           emissive_DN_SVs, emissive_DN_BBs,
                                           emissive_a0, emissive_a2, emissive_b1, emissive_Planck_mir,
                                           T_bb, T_mir, T_cav, T_ins, fp_temps)
        };

        // All values required for final calibration
        // Stored on the heap for Windows compatibility
        struct CalibrationVars
        {
            typedef float CalibrationVars1[2];
            typedef float CalibrationVars2[1354][2];
            CalibrationVars1 *RVS_1km_Emiss_BB;   // float RVS_1km_Emiss_BB[160][2];
            CalibrationVars1 *RVS_1km_Emiss_SV;   // float RVS_1km_Emiss_SV[160][2];
            CalibrationVars2 *RVS_1km_Emiss_EV;   // float RVS_1km_Emiss_EV[160][1354][2];
            CalibrationVars2 *sigma_RVS_Emiss_EV; // float sigma_RVS_Emiss_EV[160][1354][2];
            std::vector<ValsPerScan> scan_data;

            CalibrationVars()
            {
                RVS_1km_Emiss_BB = new CalibrationVars1[160];
                RVS_1km_Emiss_SV = new CalibrationVars1[160];
                RVS_1km_Emiss_EV = new CalibrationVars2[160];
                sigma_RVS_Emiss_EV = new CalibrationVars2[160];
            }

            // Schema 2 stores every detector, frame and mirror side. Legacy scalar
            // products must be reconstructed from their own emissive coefficients.
            CalibrationVars(const CalibrationVars &) = delete;
            CalibrationVars &operator=(const CalibrationVars &) = delete;

            static float number(const nlohmann::json &j, bool positive)
            {
                if (!j.is_number()) throw std::runtime_error("MODIS RVS: expected number");
                float v = j.get<float>();
                if (!std::isfinite(v) || (positive && v <= 0))
                    throw std::runtime_error("MODIS RVS: invalid value");
                return v;
            }
            static void size(const nlohmann::json &j, size_t n)
            {
                if (!j.is_array() || j.size() != n)
                    throw std::runtime_error("MODIS RVS: invalid table dimensions");
            }
            void validate() const
            {
                for (int i = 0; i < 160; ++i)
                    for (int m = 0; m < 2; ++m)
                    {
                        number(RVS_1km_Emiss_BB[i][m], true);
                        number(RVS_1km_Emiss_SV[i][m], true);
                        for (int f = 0; f < 1354; ++f)
                        {
                            number(RVS_1km_Emiss_EV[i][f][m], true);
                            number(sigma_RVS_Emiss_EV[i][f][m], false);
                        }
                    }
            }
            CalibrationVars &operator=(const nlohmann::json &j)
            {
                if (j.at("rvs_schema_version") != 2)
                    throw std::runtime_error("MODIS RVS: unsupported schema");
                scan_data = j.at("scan_data").get<std::vector<ValsPerScan>>();
                for (const char *key : {"RVS_1km_Emiss_BB", "RVS_1km_Emiss_SV",
                                       "RVS_1km_Emiss_EV", "sigma_RVS_Emiss_EV"})
                    size(j.at(key), 160);
                for (int i = 0; i < 160; ++i)
                {
                    const auto &bb = j.at("RVS_1km_Emiss_BB").at(i);
                    const auto &sv = j.at("RVS_1km_Emiss_SV").at(i);
                    const auto &ev = j.at("RVS_1km_Emiss_EV").at(i);
                    const auto &sigma = j.at("sigma_RVS_Emiss_EV").at(i);
                    size(bb, 2); size(sv, 2); size(ev, 1354); size(sigma, 1354);
                    for (int m = 0; m < 2; ++m)
                    {
                        RVS_1km_Emiss_BB[i][m] = number(bb.at(m), true);
                        RVS_1km_Emiss_SV[i][m] = number(sv.at(m), true);
                    }
                    for (int f = 0; f < 1354; ++f)
                    {
                        size(ev.at(f), 2); size(sigma.at(f), 2);
                        for (int m = 0; m < 2; ++m)
                        {
                            RVS_1km_Emiss_EV[i][f][m] = number(ev.at(f).at(m), true);
                            sigma_RVS_Emiss_EV[i][f][m] = number(sigma.at(f).at(m), false);
                        }
                    }
                }
                return *this;
            }

            ~CalibrationVars()
            {
                delete[] RVS_1km_Emiss_BB;
                delete[] RVS_1km_Emiss_SV;
                delete[] RVS_1km_Emiss_EV;
                delete[] sigma_RVS_Emiss_EV;
            }
        };

        inline void to_json(nlohmann::json &j, const CalibrationVars &v)
        {
            v.validate();
            j = nlohmann::json::object();
            j["rvs_schema_version"] = 2;
            j["scan_data"] = v.scan_data;
            for (int i = 0; i < 160; ++i)
            {
                j["RVS_1km_Emiss_BB"][i] = v.RVS_1km_Emiss_BB[i];
                j["RVS_1km_Emiss_SV"][i] = v.RVS_1km_Emiss_SV[i];
                j["RVS_1km_Emiss_EV"][i] = v.RVS_1km_Emiss_EV[i];
                j["sigma_RVS_Emiss_EV"][i] = v.sigma_RVS_Emiss_EV[i];
            }
        }

        namespace precompute
        {
            double unix_to_tai93(double utc);
            nlohmann::json select_emissive_coefficients(nlohmann::json raw, bool aqua, double utc);
            // RVS calculation
            void calculate_rvs_correction(Coefficients_Emissive &Sat_CoeffsE, CalibrationVars &cvars);

            // SV, etc AVG
            int get_emmissive_view_avg(nlohmann::json &d_vars, std::string type, int channel, int det, int scan);

            // Temperatures
            double get_bb_temperature(nlohmann::json &d_vars, bool is_aqua, int scan);
            double get_mir_temperature(nlohmann::json &d_vars, bool is_aqua, int scan);
            double get_cav_temperature(nlohmann::json &d_vars, bool is_aqua, int scan);
            double get_ins_temperature(nlohmann::json &d_vars, bool is_aqua, int scan);
            void get_fp_temperature(nlohmann::json &d_vars, bool is_aqua, double *fp_temps, int scan);

            // Planck, to compute radiance
            bool Calculate_Planck(float *RSR, float *wl, int size, float T, float *planck);

            // Calibration coeffs
            bool get_emissive_coeffs(Coefficients_Emissive &Sat_CoeffsE, bool is_aqua, CalibrationVars &cvars, double &a0, double &a2, double &b1, float &L_sm, int DN_sv, int DN_bb, ValsPerScan &scani, int D_emiss);

            // Precompute all variables
            nlohmann::json precomputeVars(satdump::products::ImageProduct *d_products, nlohmann::json d_vars, bool is_aqua);
        };

        // The actual calibrator! - Based on the MODIS ground processing SW, re-written in many places
        class EosMODISCalibrator : public satdump::products::ImageCalibrator
        {
        private:
            bool is_aqua = false;

            CalibrationVars cvars;

            double compute_emissive(int channel, int pos_x, int pos_y, uint32_t px_val);
            double compute_reflective(int channel, int pos_x, int pos_y, uint32_t px_val);

            // Coefficients_Reflective Sat_CoeffsR; // This is WIP
            std::unique_ptr<Coefficients_Emissive> Sat_CoeffsE;

            // BowTie LUTs
            std::vector<std::vector<int>> bowtie_lut_1km;

        public:
            EosMODISCalibrator(satdump::products::ImageProduct *p, nlohmann::json c)
                : satdump::products::ImageCalibrator(p, c)
            {
                is_aqua = c["is_aqua"];
                auto selected = precompute::select_emissive_coefficients(c.at("vars").at("c_emissive"), is_aqua,
                    p->has_product_timestamp() ? p->get_product_timestamp() : -1);
                Sat_CoeffsE = std::make_unique<Coefficients_Emissive>(selected);
                const auto &saved = c.at("vars").at("cvars");
                if (!saved.contains("rvs_schema_version"))
                {
                    for (const char *key : {"RVS_1km_Emiss_BB", "RVS_1km_Emiss_SV",
                                           "RVS_1km_Emiss_EV", "sigma_RVS_Emiss_EV"})
                        if (!saved.at(key).is_number())
                            throw std::runtime_error("MODIS RVS: unrecognized legacy schema");
                    cvars.scan_data = saved.at("scan_data").get<std::vector<ValsPerScan>>();
                    precompute::calculate_rvs_correction(*Sat_CoeffsE, cvars);
                    cvars.validate();
                }
                else
                    cvars = saved;

                const int algorithm = c.at("vars").value("calibration_algorithm_version", 1);
                if (algorithm != 1 && algorithm != 2)
                    throw std::runtime_error("MODIS calibration: unsupported algorithm version");
                if (algorithm == 1)
                {
                    // A0/A2 and b1 form one polynomial. Recompute all three from
                    // saved OBC DN/temperatures; replacing A0/A2 alone is invalid.
                    for (auto &scan : cvars.scan_data)
                    {
                        if (!scan.valid) continue;
                        for (int d=0; d<160; ++d)
                        {
                            if (precompute::get_emissive_coeffs(*Sat_CoeffsE, is_aqua, cvars,
                                    scan.emissive_a0[d], scan.emissive_a2[d], scan.emissive_b1[d],
                                    scan.emissive_Planck_mir[d], scan.emissive_DN_SVs[d],
                                    scan.emissive_DN_BBs[d], scan, d))
                                scan.emissive_a0[d] = -1000;
                        }
                    }
                    c["vars"]["c_emissive"] = selected;
                    c["vars"]["cvars"] = cvars;
                    c["vars"]["calibration_algorithm_version"] = 2;
                    p->set_calibration("eos_modis", c); // In-memory provenance; input file is unchanged.
                }
                bowtie_lut_1km = c["bowtie_lut_1km"];
            }
            ~EosMODISCalibrator()
            {
                // Coefficients are owned by unique_ptr, including on load failure.
            }

            double compute(int channel, int pos_x, int pos_y, uint32_t px_val);
        };
    }
}
