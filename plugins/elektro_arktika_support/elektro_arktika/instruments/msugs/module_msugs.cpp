#include "module_msugs.h"
#include "common/simple_deframer.h"
#include "common/utils.h"
#include "image/io.h"
#include "imgui/imgui.h"
#include "logger.h"
#include "products/image/channel_transform.h"
#include "utils/binary.h"
#include "utils/stats.h"
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>

#include "products/dataset.h"
#include "products/image_product.h"

#include "common/tracking/tle.h"
#include "core/resources.h"
#include "nlohmann/json_utils.h"
#include "init.h" // satdump::db_keplers (TLE registry)

namespace elektro_arktika
{
    namespace msugs
    {
        MSUGSDecoderModule::MSUGSDecoderModule(std::string input_file, std::string output_file_hint, nlohmann::json parameters)
            : satdump::pipeline::base::FileStreamToFileStreamModule(input_file, output_file_hint, parameters)
        {
            fsfsm_enable_output = false;
            apply_correction = parameters.contains("apply_correction") ? parameters["apply_correction"].get<bool>() : false;

            is_arktika = parameters.contains("is_arktika") ? parameters["is_arktika"].get<bool>() : false;
            if (parameters.contains("satellite_number"))
                sat_num = parameters["satellite_number"].is_string() ? std::stoi(parameters["satellite_number"].get<std::string>()) : parameters["satellite_number"].get<int>();
            else
                sat_num = 0;
        }

        void MSUGSDecoderModule::process()
        {

            std::string directory = d_output_file_hint.substr(0, d_output_file_hint.rfind('/')) + "/MSU-GS";

            uint8_t cadu[1024];

            def::SimpleDeframer deframerVIS1(0x0218a7a392dd9abf, 64, 121680, 10, true);
            def::SimpleDeframer deframerVIS2(0x0218a7a392dd9abf, 64, 121680, 10, true);
            def::SimpleDeframer deframerVIS3(0x0218a7a392dd9abf, 64, 121680, 10, true);
            def::SimpleDeframer deframerIR(0x0218a7a392dd9abf, 64, 14560, 10, true);
            // def::SimpleDeframer deframerUnknown(0xa6007c, 24, 1680, 0, false);

            std::ofstream data_unknown(directory + "/data_unknown.bin", std::ios::binary);

            logger->info("Demultiplexing and deframing...");

            double last_val = 0;

            while (should_run())
            {
                // Read buffer
                read_data((uint8_t *)cadu, 1024);

                int vcid = (cadu[5] >> 1) & 7;
                int vcid_2 = (cadu[11] >> 1) & 7;

                if ((vcid == 2) || (vcid_2 == 2))
                {
                    std::vector<std::vector<uint8_t>> frames = deframerVIS1.work(&cadu[24], 1024 - 24);
                    for (std::vector<uint8_t> &frame : frames)
                    {
                        vis1_reader.pushFrame(&frame[0], apply_correction);

                        uint8_t vals[7];
                        for (int i = 0; i < 7; i++)
                            vals[6 - i] = satdump::reverseBits(frame[15200 + i]);
                        for (int i = 0; i < 7; i++)
                            frame[15200 + i] = vals[i];

#if 0
                        double val = (uint64_t)frame[15202] << 16 | (uint64_t)frame[15203] << 8 | (uint64_t)frame[15204];
                        val = (val / 16777215.0) * 360;
                        printf("%4.4f %4.4f\n", val, val - last_val);
                        last_val = val;
#endif

                        data_unknown.write((char *)frame.data(), frame.size());
                    }
                }
                else if ((vcid == 5) || (vcid_2 == 5))
                {
                    std::vector<std::vector<uint8_t>> frames = deframerVIS2.work(&cadu[24], 1024 - 24);
                    for (std::vector<uint8_t> &frame : frames)
                        vis2_reader.pushFrame(&frame[0], apply_correction);
                }
                else if ((vcid == 3) || (vcid_2 == 3))
                {
                    std::vector<std::vector<uint8_t>> frames = deframerVIS3.work(&cadu[24], 1024 - 24);
                    for (std::vector<uint8_t> &frame : frames)
                        vis3_reader.pushFrame(&frame[0], apply_correction);
                }
                else if ((vcid == 4) || (vcid_2 == 4))
                {
                    std::vector<std::vector<uint8_t>> frames = deframerIR.work(&cadu[24], 1024 - 24);
                    for (std::vector<uint8_t> &frame : frames)
                        infr_reader.pushFrame(&frame[0]);
                }

                // Unknown additional data, 0xa6007c ASM 1680-bits frames
                /*{
                    // datatest.write((char *)&cadu[12], 10); // , no idea what that is yet
                    std::vector<std::vector<uint8_t>> frames = deframerUnknown.work(&cadu[12], 10);
                    infr_frames += frames.size();
                    for (std::vector<uint8_t> &frame : frames)
                    {
                        int marker = (frame[3] >> 1) & 0b111;
                        // logger->error(marker);
                        if (marker == 5) // 0, 2, 3, 4, 5
                            data_unknown.write((char *)frame.data(), frame.size());
                    }
                }*/
            }

            // data_unknown.close();
            cleanup();

            // TODOREWORK satelliteID
            std::string sat_name = "ELEKTRO-L";

            // Products dataset
            satdump::products::DataSet dataset;
            dataset.satellite_name = sat_name;
            dataset.timestamp = time(0); // satdump::get_median(vis1_reader.timestamps);

            logger->info("----------- MSU-GS");
            logger->info("MSU-GS CH1 Lines        : " + std::to_string(vis1_reader.frames));
            logger->info("MSU-GS CH2 Lines        : " + std::to_string(vis2_reader.frames));
            logger->info("MSU-GS CH3 Lines        : " + std::to_string(vis3_reader.frames));
            logger->info("MSU-GS IR Frames        : " + std::to_string(infr_reader.frames));

            logger->info("Writing images.... (Can take a while)");

            if (!std::filesystem::exists(directory))
                std::filesystem::create_directory(directory);

            nlohmann::json sat_cfg;
            if (is_arktika && resources::resourceExists("elektro/m" + std::to_string(sat_num) + "_cfg.json"))
                sat_cfg = loadJsonFile(resources::getResourcePath("elektro/m" + std::to_string(sat_num) + "_cfg.json"));
            else if (resources::resourceExists("elektro/l" + std::to_string(sat_num) + "_cfg.json"))
                sat_cfg = loadJsonFile(resources::getResourcePath("elektro/l" + std::to_string(sat_num) + "_cfg.json"));
            else
                logger->error("No further MSU-GS processing will be performed for this ELEKTRO sat!");

            // --- Geo-referencing (re-enabled; upstream had this as TODOREWORK) --------------
            // Attach the MSU-GS scan projection ("normal_single_xy_line") + TLE + per-line
            // timestamps so the raw VIS scan can be reprojected to a geo-referenced disk and have
            // a lat/lon grid + coastlines/borders overlaid downstream. sat_num comes from the
            // pipeline "satellite_number" param (mappi passes it per ELEKTRO satellite).
            // NORAD + nominal sub-satellite longitude (deg E) per ELEKTRO. sub_lon drives the GEOS
            // projection (lon0); a wrong value puts the disk at the wrong longitude, so it MUST come
            // from the real satellite -- mappi passes "satellite_number" in the pipeline params.
            int msugs_norad = 0;
            double msugs_sub_lon = 0;
            bool msugs_sat_known = false;
            if (!is_arktika)
                switch (sat_num)
                {
                case 2: msugs_norad = 41105; msugs_sub_lon = -14.5; msugs_sat_known = true; break; // ELEKTRO-L 2
                case 3: msugs_norad = 44903; msugs_sub_lon = 165.8; msugs_sat_known = true; break; // ELEKTRO-L 3
                case 4: msugs_norad = 55506; msugs_sub_lon = 165.8; msugs_sat_known = true; break; // ELEKTRO-L 4 (verify slot)
                case 5: msugs_norad = 67756; msugs_sub_lon = 76.09; msugs_sat_known = true; break; // ELEKTRO-L 5
                default: break;                                                                     // unknown -> no geo-referencing
                }
            if (!msugs_sat_known)
                logger->warn("MSU-GS: unknown satellite_number=%d -> no geo-referencing. mappi must pass it.", sat_num);
            std::optional<satdump::TLE> msugs_tle;
            if (msugs_norad != 0 && satdump::db_keplers)
                msugs_tle = satdump::db_keplers->get_from_norad_time(msugs_norad, dataset.timestamp);
            const std::string msugs_proj_res = "projections_settings/elektro_l3_msugs_vis2.json";
            const bool msugs_can_project = msugs_tle.has_value() && resources::resourceExists(msugs_proj_res);
            if (!msugs_can_project)
                logger->warn("MSU-GS: no TLE/proj for sat_num=%d (norad=%d) -> products NOT geo-referenced", sat_num, msugs_norad);
            else
                logger->info("MSU-GS: geo-referencing enabled (norad=%d)", msugs_norad);

            // The reader's per-line timestamps are unusable: msu_vis_reader decodes the onboard clock
            // with `data[10] << 32` on a uint8_t (UB) -> garbage (~7e16). ELEKTRO is geostationary, so
            // exact per-line time is not needed to place the disk; synthesize a uniform scan ramp around
            // the processing time so the projection's TLE lands on the correct sub-satellite longitude.
            std::vector<double> msugs_ts(vis1_reader.timestamps.size());
            {
                const double scan_dur = 600.0; // ~10 min MSU-GS full-disk scan
                const double t_start = (double)dataset.timestamp - scan_dur;
                const size_t n = msugs_ts.size();
                for (size_t i = 0; i < n; i++)
                    msugs_ts[i] = t_start + scan_dur * (n > 1 ? (double)i / (double)(n - 1) : 0.0);
            }

            // MSUVIS1 TODOREWORK
            {
                ////////////////////////////////////////// mtvza_status = SAVING;
                std::string directory = d_output_file_hint.substr(0, d_output_file_hint.rfind('/')) + "/MSUGS_VIS1";

                if (!std::filesystem::exists(directory))
                    std::filesystem::create_directory(directory);

                //   logger->info("----------- KMSS MSU-100 1");
                //   logger->info("Lines : " + std::to_string(kmss_lines));

                satdump::products::ImageProduct msuvis_product;
                msuvis_product.instrument_name = "msugs_vis";
                //                    msuvis_products.has_timestamps = true; // TODOREWORK
                //                    msuvis_products.set_tle(satdump::general_tle_registry.get_from_norad(norad));
                //                    msuvis_products.set_timestamps(timestamps);
                //     msuvis_product.set_proj_cfg(loadJsonFile(resources::getResourcePath("projections_settings/meteor_m2-2_kmss_msu100_1.json")));

                satdump::ChannelTransform t1, t2, t3;
                t1.init_none(), t2.init_none(), t3.init_none();
                if (!sat_cfg["msu_vis_1"]["1"].is_null())
                    t1 = sat_cfg["msu_vis_1"]["1"];
                if (!sat_cfg["msu_vis_1"]["2"].is_null())
                    t2 = sat_cfg["msu_vis_1"]["2"];
                if (!sat_cfg["msu_vis_1"]["3"].is_null())
                    t3 = sat_cfg["msu_vis_1"]["3"];

                msuvis_product.images.push_back({0, "MSUGS-VIS-1", "1", vis1_reader.getImage1(), 10, t1});
                msuvis_product.images.push_back({1, "MSUGS-VIS-2", "2", vis2_reader.getImage1(), 10, t2});
                msuvis_product.images.push_back({2, "MSUGS-VIS-3", "3", vis3_reader.getImage1(), 10, t3});

                if (msugs_can_project)
                    msuvis_product.set_proj_cfg_tle_timestamps(loadJsonFile(resources::getResourcePath(msugs_proj_res)),
                                                               msugs_tle, msugs_ts);

                msuvis_product.save(directory);
                dataset.products_list.push_back("MSUGS_VIS1");

                ////////////////////////////////////////////////     mtvza_status = DONE;
            }

            // MSUVIS2 TODOREWORK
            {
                ////////////////////////////////////////// mtvza_status = SAVING;
                std::string directory = d_output_file_hint.substr(0, d_output_file_hint.rfind('/')) + "/MSUGS_VIS2";

                if (!std::filesystem::exists(directory))
                    std::filesystem::create_directory(directory);

                //   logger->info("----------- KMSS MSU-100 1");
                //   logger->info("Lines : " + std::to_string(kmss_lines));

                satdump::products::ImageProduct msuvis_product;
                msuvis_product.instrument_name = "msugs_vis";
                //                    msuvis_products.has_timestamps = true; // TODOREWORK
                //                    msuvis_products.set_tle(satdump::db_tle.get_from_norad(norad));
                //                    msuvis_products.set_timestamps(timestamps);
                // msuvis_product.set_proj_cfg_tle_timestamps(loadJsonFile(resources::getResourcePath("projections_settings/elektro_l3_msugs_vis2.json")),
                //                                            satdump::db_tle->get_from_norad(44903), vis1_reader.timestamps);

                satdump::ChannelTransform t1, t2, t3;
                t1.init_none(), t2.init_none(), t3.init_none();
                if (!sat_cfg["msu_vis_2"]["1"].is_null())
                    t1 = sat_cfg["msu_vis_2"]["1"];
                if (!sat_cfg["msu_vis_2"]["2"].is_null())
                    t2 = sat_cfg["msu_vis_2"]["2"];
                if (!sat_cfg["msu_vis_2"]["3"].is_null())
                    t3 = sat_cfg["msu_vis_2"]["3"];

                msuvis_product.images.push_back({0, "MSUGS-VIS-1", "1", vis1_reader.getImage2(), 10, t1});
                msuvis_product.images.push_back({1, "MSUGS-VIS-2", "2", vis2_reader.getImage2(), 10, t2});
                msuvis_product.images.push_back({2, "MSUGS-VIS-3", "3", vis3_reader.getImage2(), 10, t3});

                if (msugs_can_project)
                    msuvis_product.set_proj_cfg_tle_timestamps(loadJsonFile(resources::getResourcePath(msugs_proj_res)),
                                                               msugs_tle, msugs_ts);

                msuvis_product.save(directory);
                dataset.products_list.push_back("MSUGS_VIS2");

                ////////////////////////////////////////////////     mtvza_status = DONE;
            }

#if 0
            channels_statuses[0] = channels_statuses[1] = channels_statuses[2] = PROCESSING;
            image::Image image1 = vis1_reader.getImage();
            image::Image image2 = vis2_reader.getImage();
            image::Image image3 = vis3_reader.getImage();

            //     image1.crop(0, 1421, 12008, 1421 + 12008);
            channels_statuses[0] = SAVING;
            image::save_img(image1, directory + "/MSU-GS-1");
            channels_statuses[0] = DONE;

            //     image2.crop(0, 1421 + 1804, 12008, 1421 + 1804 + 12008);
            channels_statuses[1] = SAVING;
            image::save_img(image2, directory + "/MSU-GS-2");
            channels_statuses[1] = DONE;

            //    image3.crop(0, 1421 + 3606, 12008, 1421 + 3606 + 12008);
            channels_statuses[2] = SAVING;
            image::save_img(image3, directory + "/MSU-GS-3");
            channels_statuses[2] = DONE;
#endif

            // --- IR product (geo-referenced full disk via a static GEOS projection) ----------
            // The 7 IR channels (4..10) form a clean geostationary full disk. Unlike the raw VIS
            // scan, this is a regular grid, so a standard GEOS projection (like MSG SEVIRI's) makes
            // it a proper geo-referenced full disk with grid/coastlines overlay. Params below are an
            // initial calibration (disk centre + scale) to be refined against coastlines.
            {
                std::string ir_dir = d_output_file_hint.substr(0, d_output_file_hint.rfind('/')) + "/MSUGS_IR";
                if (!std::filesystem::exists(ir_dir))
                    std::filesystem::create_directory(ir_dir);

                satdump::products::ImageProduct msuir_product;
                msuir_product.instrument_name = "msugs_ir";
                for (int i = 0; i < 7; i++)
                {
                    satdump::ChannelTransform t; t.init_none();
                    msuir_product.images.push_back({i, "MSU-GS-" + std::to_string(i + 4), std::to_string(i + 4), infr_reader.getImage(i), 10, t});
                }

                if (!msuir_product.images.empty() && msugs_sat_known)
                {
                    // NOTE: the GEOS json key is "lon0" in DEGREES (proj_json.h from_json does
                    // lam0 = lon0*DEG2RAD). A "lam0" key is silently IGNORED -- don't use it.
                    const double SX = 3752.0, SY = -3752.0; // projection-plane m/px (calib)
                    const double CX = 1647.0, CY = 1700.0;  // disk centre px (calib)
                    nlohmann::json ir_proj;
                    ir_proj["type"] = "geos";
                    ir_proj["altitude"] = 35785831.0;
                    ir_proj["sweep_x"] = false;
                    ir_proj["lon0"] = msugs_sub_lon;
                    ir_proj["scalar_x"] = SX;
                    ir_proj["scalar_y"] = SY;
                    ir_proj["offset_x"] = -CX * SX;
                    ir_proj["offset_y"] = -CY * SY;
                    ir_proj["width"] = (int)msuir_product.images[0].image.width();
                    ir_proj["height"] = (int)msuir_product.images[0].image.height();
                    msuir_product.set_proj_cfg(ir_proj);
                    logger->info("MSU-GS IR: GEOS proj attached (lon0=%.2f, %dx%d)", msugs_sub_lon,
                                 (int)msuir_product.images[0].image.width(), (int)msuir_product.images[0].image.height());
                }
                msuir_product.save(ir_dir);
                dataset.products_list.push_back("MSUGS_IR");
            }

            for (int i = 0; i < 7; i++)
            {
                channels_statuses[3 + i] = PROCESSING;
                logger->info("Channel IR " + std::to_string(i + 4) + "...");
                image::Image img = infr_reader.getImage(i);
                //        img.crop(183, 3294);
                channels_statuses[3 + i] = SAVING;
                image::save_img(img, directory + "/MSU-GS-" + std::to_string(i + 4));
                channels_statuses[3 + i] = DONE;
            }

            dataset.save(d_output_file_hint.substr(0, d_output_file_hint.rfind('/')));
        }

        void MSUGSDecoderModule::drawUI(bool window)
        {
            ImGui::Begin("ELEKTRO / ARKTIKA MSU-GS Decoder", NULL, window ? 0 : NOWINDOW_FLAGS);

            if (ImGui::BeginTable("##msugstable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
            {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text("MSU-GS Channel");
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("Frames");
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("Status");

                for (int i = 0; i < 10; i++)
                {
                    int frames = 0;

                    if (i == 0)
                        frames = vis1_reader.frames;
                    else if (i == 1)
                        frames = vis2_reader.frames;
                    else if (i == 2)
                        frames = vis3_reader.frames;
                    else
                        frames = infr_reader.frames;

                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("Channel %d", i + 1);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextColored(style::theme.green, "%d", frames);
                    ImGui::TableSetColumnIndex(2);
                    drawStatus(channels_statuses[i]);
                }

                ImGui::EndTable();
            }

            drawProgressBar();

            ImGui::End();
        }

        std::string MSUGSDecoderModule::getID() { return "elektro_arktika_msugs"; }

        std::shared_ptr<satdump::pipeline::ProcessingModule> MSUGSDecoderModule::getInstance(std::string input_file, std::string output_file_hint, nlohmann::json parameters)
        {
            return std::make_shared<MSUGSDecoderModule>(input_file, output_file_hint, parameters);
        }
    } // namespace msugs
} // namespace elektro_arktika
