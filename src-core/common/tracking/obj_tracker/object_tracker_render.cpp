#include "common/geodetic/geodetic_coordinates.h"
#include "common/tracking/tle.h"
#include "core/style.h"
#include "i18n.h"
#include "imgui/imgui.h"
#include "imgui/imgui_stdlib.h"
#include "init.h"
#include "object_tracker.h"
#include "utils/string.h"
#include "utils/time.h"

namespace satdump
{
    void ObjectTracker::renderPolarPlot()
    {
        const TrackingRuntimeState tracking_state = getTrackingRuntimeState();
        const RotatorState rotator_state = getRotatorState();
        const RotatorRuntimeConfig rotator_config = getRotatorRuntimeConfig();
        std::shared_ptr<rotator::RotatorHandler> handler;
        {
            std::lock_guard<std::mutex> lock(rotator_handler_mtx);
            handler = rotator_handler;
        }

        int d_pplot_size = ImGui::GetWindowContentRegionMax().x;
        ImDrawList *draw_list = ImGui::GetWindowDrawList();
        draw_list->AddRectFilled(ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetCursorScreenPos().x + d_pplot_size, ImGui::GetCursorScreenPos().y + d_pplot_size), style::theme.widget_bg);

        // Draw the "target-like" plot with elevation rings
        float radius = 0.45;
        float radius1 = d_pplot_size * radius * (3.0 / 9.0);
        float radius2 = d_pplot_size * radius * (6.0 / 9.0);
        float radius3 = d_pplot_size * radius * (9.0 / 9.0);

        draw_list->AddCircle({ImGui::GetCursorScreenPos().x + (d_pplot_size / 2), ImGui::GetCursorScreenPos().y + (d_pplot_size / 2)}, radius1, style::theme.green, 0, 2);
        draw_list->AddCircle({ImGui::GetCursorScreenPos().x + (d_pplot_size / 2), ImGui::GetCursorScreenPos().y + (d_pplot_size / 2)}, radius2, style::theme.green, 0, 2);
        draw_list->AddCircle({ImGui::GetCursorScreenPos().x + (d_pplot_size / 2), ImGui::GetCursorScreenPos().y + (d_pplot_size / 2)}, radius3, style::theme.green, 0, 2);

        draw_list->AddLine({ImGui::GetCursorScreenPos().x + (d_pplot_size / 2), ImGui::GetCursorScreenPos().y},
                           {ImGui::GetCursorScreenPos().x + (d_pplot_size / 2), ImGui::GetCursorScreenPos().y + d_pplot_size}, style::theme.green, 2);
        draw_list->AddLine({ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + (d_pplot_size / 2)},
                           {ImGui::GetCursorScreenPos().x + d_pplot_size, ImGui::GetCursorScreenPos().y + (d_pplot_size / 2)}, style::theme.green, 2);

        // Draw the satellite's trace
        std::vector<SatAzEl> pass_points;
        {
            std::lock_guard<std::mutex> lock(upcoming_passes_mtx);
            pass_points = upcoming_pass_points;
        }

        if (pass_points.size() > 1)
        {
            for (size_t i = 0; i < pass_points.size() - 1; i++)
            {
                const auto &p1 = pass_points[i];
                const auto &p2 = pass_points[i + 1];
                float point_x1, point_x2, point_y1, point_y2;
                point_x1 = point_x2 = ImGui::GetCursorScreenPos().x + (d_pplot_size / 2);
                point_y1 = point_y2 = ImGui::GetCursorScreenPos().y + (d_pplot_size / 2);

                point_x1 += az_el_to_plot_x(d_pplot_size, radius, p1.az, p1.el);
                point_y1 -= az_el_to_plot_y(d_pplot_size, radius, p1.az, p1.el);

                point_x2 += az_el_to_plot_x(d_pplot_size, radius, p2.az, p2.el);
                point_y2 -= az_el_to_plot_y(d_pplot_size, radius, p2.az, p2.el);

                draw_list->AddLine({point_x1, point_y1}, {point_x2, point_y2}, style::theme.orange, 2.0);
            }
        }

        // Draw the current satellite position
        if (tracking_state.sat_current_pos.el > 0)
        {
            float point_x = ImGui::GetCursorScreenPos().x + (d_pplot_size / 2);
            float point_y = ImGui::GetCursorScreenPos().y + (d_pplot_size / 2);

            point_x += az_el_to_plot_x(d_pplot_size, radius, tracking_state.sat_current_pos.az, tracking_state.sat_current_pos.el);
            point_y -= az_el_to_plot_y(d_pplot_size, radius, tracking_state.sat_current_pos.az, tracking_state.sat_current_pos.el);

            draw_list->AddCircleFilled({point_x, point_y}, 5 * ui_scale, style::theme.red);
        }

        if (handler && handler->is_connected())
        {
#if 1
            {
                float point_x = ImGui::GetCursorScreenPos().x + (d_pplot_size / 2);
                float point_y = ImGui::GetCursorScreenPos().y + (d_pplot_size / 2);

                point_x += az_el_to_plot_x(d_pplot_size, radius, rotator_state.current_pos.az, rotator_state.current_pos.el);
                point_y -= az_el_to_plot_y(d_pplot_size, radius, rotator_state.current_pos.az, rotator_state.current_pos.el);

                draw_list->AddCircle({point_x, point_y}, 9 * ui_scale, style::theme.light_cyan, 0, 2.0);
            }
#else // WIP, the idea is to draw the *actual* antenna beamwidth
            {
                float beamwidth = 10;

                for (int i = 0; i < 50; i++)
                {
                    float point_x = ImGui::GetCursorScreenPos().x + (d_pplot_size / 2);
                    float point_y = ImGui::GetCursorScreenPos().y + (d_pplot_size / 2);
                    float point_x2 = ImGui::GetCursorScreenPos().x + (d_pplot_size / 2);
                    float point_y2 = ImGui::GetCursorScreenPos().y + (d_pplot_size / 2);

                    float az1 = rotator_state.req_pos.az + beamwidth * sin((i / 50.0) * 2 * M_PI);
                    float el1 = rotator_state.req_pos.el + beamwidth * cos((i / 50.0) * 2 * M_PI);

                    int y = i + 1;

                    float az2 = rotator_state.req_pos.az + beamwidth * sin((y / 50.0) * 2 * M_PI);
                    float el2 = rotator_state.req_pos.el + beamwidth * cos((y / 50.0) * 2 * M_PI);

                    point_x += az_el_to_plot_x(d_pplot_size, radius, az1, el1);
                    point_y -= az_el_to_plot_y(d_pplot_size, radius, az1, el1);

                    point_x2 += az_el_to_plot_x(d_pplot_size, radius, az2, el2);
                    point_y2 -= az_el_to_plot_y(d_pplot_size, radius, az2, el2);

                    draw_list->AddLine({point_x, point_y}, {point_x2, point_y2}, style::theme.light_cyan, 2.0);
                }
            }
#endif

            if (rotator_config.engaged)
            {
                float point_x = ImGui::GetCursorScreenPos().x + (d_pplot_size / 2);
                float point_y = ImGui::GetCursorScreenPos().y + (d_pplot_size / 2);

                point_x += az_el_to_plot_x(d_pplot_size, radius, rotator_state.req_pos.az, rotator_state.req_pos.el);
                point_y -= az_el_to_plot_y(d_pplot_size, radius, rotator_state.req_pos.az, rotator_state.req_pos.el);

                draw_list->AddLine({point_x - 5 * ui_scale, point_y}, {point_x - 12 * ui_scale, point_y}, style::theme.light_cyan, 2.0);
                draw_list->AddLine({point_x + 5 * ui_scale, point_y}, {point_x + 12 * ui_scale, point_y}, style::theme.light_cyan, 2.0);
                draw_list->AddLine({point_x, point_y - 5 * ui_scale}, {point_x, point_y - 12 * ui_scale}, style::theme.light_cyan, 2.0);
                draw_list->AddLine({point_x, point_y + 5 * ui_scale}, {point_x, point_y + 12 * ui_scale}, style::theme.light_cyan, 2.0);
            }
        }
#if 1
        if (tracking_state.next_aos_time != 0 && tracking_state.next_los_time != 0)
        {
            double timeOffset = 0, ctime = getTime() + rotator_config.tracking_time_offset + static_cast<double>(rotator_config.time_delta_ms) / 1e3;
            if (tracking_state.next_aos_time > ctime)
                timeOffset = tracking_state.next_aos_time - ctime;
            else
                timeOffset = tracking_state.next_los_time - ctime;

            int hours = timeOffset / 3600;
            int minutes = fmod(timeOffset / 60, 60);
            int seconds = fmod(timeOffset, 60);

            std::string time_dis =
                (hours < 10 ? "0" : "") + std::to_string(hours) + ":" + (minutes < 10 ? "0" : "") + std::to_string(minutes) + ":" + (seconds < 10 ? "0" : "") + std::to_string(seconds);

            auto &style = ImGui::GetStyle();
            ImVec2 cur = ImGui::GetCursorPos();
            ImVec2 curs = ImGui::GetCursorScreenPos();
            std::string obj_name = "None";
            {
                std::lock_guard<std::mutex> lock(general_mutex);
                if (tracking_mode == TRACKING_HORIZONS)
                    obj_name = horizonsoptions[current_horizons_id].second;
                else if (tracking_mode == TRACKING_SATELLITE)
                    obj_name = satoptions[current_satellite_id];
            }
            ImVec2 size = ImGui::CalcTextSize(obj_name.c_str());
            draw_list->AddRectFilled(curs, ImVec2(curs.x + size.x + 2 * style.FramePadding.x, curs.y + size.y), style::theme.overlay_bg);
            ImGui::TextColored(style::theme.green, "%s", obj_name.c_str());
            curs = ImGui::GetCursorScreenPos();
            char buff[9];
            snprintf(buff, sizeof(buff), "Az: %.1f", tracking_state.sat_current_pos.az);
            size = ImGui::CalcTextSize(buff);
            draw_list->AddRectFilled(curs, ImVec2(curs.x + size.x + 2 * style.FramePadding.x, curs.y + size.y), style::theme.overlay_bg);
            ImGui::TextColored(style::theme.green, "Az: %.1f", tracking_state.sat_current_pos.az);
            curs = ImGui::GetCursorScreenPos();
            snprintf(buff, sizeof(buff), "El: %.1f", tracking_state.sat_current_pos.el);
            size = ImGui::CalcTextSize(buff);
            draw_list->AddRectFilled(curs, ImVec2(curs.x + size.x + 2 * style.FramePadding.x, curs.y + size.y), style::theme.overlay_bg);
            ImGui::TextColored(style::theme.green, "El: %.1f", tracking_state.sat_current_pos.el);

            if (tracking_state.next_aos_time != -1 && tracking_state.next_los_time != -1)
            {
                if (tracking_state.next_aos_time > ctime)
                    size = ImGui::CalcTextSize(("AOS in" + time_dis).c_str());
                else
                    size = ImGui::CalcTextSize(("LOS in" + time_dis).c_str());
            }

            ImGui::SetCursorPosY(cur.y + d_pplot_size - 20 * ui_scale);
            curs = ImGui::GetCursorScreenPos();
            draw_list->AddRectFilled(curs, ImVec2(curs.x + size.x + 2 * style.FramePadding.x, curs.y + size.y), style::theme.overlay_bg);
            ImGui::TextColored(style::theme.green, "%s in %s", tracking_state.next_aos_time > ctime ? "AOS" : "LOS", time_dis.c_str());

            ImGui::SetCursorPos(cur);
        }
#endif
        ImGui::Dummy(ImVec2(d_pplot_size + 3 * ui_scale, d_pplot_size + 3 * ui_scale));
    }

    void ObjectTracker::renderSelectionMenu()
    {
        bool update_global = false;

        if (backend_needs_update)
            style::beginDisabled();

        if (ImGui::BeginTable("##trackingradiotable", 2, ImGuiTableFlags_None))
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (ImGui::RadioButton("Satellites", tracking_mode == TRACKING_SATELLITE))
            {
                tracking_mode = TRACKING_SATELLITE;
                update_global = true;
            }
            ImGui::TableSetColumnIndex(1);
            if (ImGui::RadioButton("Horizons", tracking_mode == TRACKING_HORIZONS))
            {
                if (horizonsoptions.size() == 1)
                    horizonsoptions = pullHorizonsList();
                tracking_mode = TRACKING_HORIZONS;
                update_global = true;
            }
            ImGui::EndTable();
        }

        ImGui::SetNextItemWidth(ImGui::GetWindowContentRegionMax().x);
        if (tracking_mode == TRACKING_HORIZONS)
        {
            if (ImGui::BeginCombo("###horizonsselectcombo", horizonsoptions[current_horizons_id].second.c_str()))
            {
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
                ImGui::InputTextWithHint("##horizonssatellitetracking", u8"\uf422   Search", &horizons_searchstr);
                for (int i = 0; i < (int)horizonsoptions.size(); i++)
                {
                    bool show = true;
                    if (horizons_searchstr.size() != 0)
                        show = satdump::isStringPresent(horizonsoptions[i].second, horizons_searchstr);
                    if (show)
                    {
                        if (ImGui::Selectable(horizonsoptions[i].second.c_str(), i == current_horizons_id))
                        {
                            current_horizons_id = i;
                            update_global = true;
                        }
                    }
                }
                ImGui::EndCombo();
            }

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Horizons ID %d", horizonsoptions[current_horizons_id].first);
        }
        else if (tracking_mode == TRACKING_SATELLITE)
        {
            if (ImGui::BeginCombo("###satelliteselectcombo", satoptions[current_satellite_id].c_str()))
            {
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
                ImGui::InputTextWithHint("##searchsatellitetracking", u8"\uf422   Search", &satellite_searchstr);
                for (int i = 0; i < (int)satoptions.size(); i++)
                {
                    bool show = true;
                    if (satellite_searchstr.size() != 0)
                        show = isStringPresent(satoptions[i], satellite_searchstr);
                    if (show)
                    {
                        if (ImGui::Selectable(satoptions[i].c_str(), i == current_satellite_id))
                        {
                            current_satellite_id = i;
                            update_global = true;
                        }
                    }
                }
                ImGui::EndCombo();
            }

            if (ImGui::IsItemHovered())
            {
                auto &reg = db_keplers->all_;
                ImGui::SetTooltip("NORAD ID %d", reg[current_satellite_id].norad);
            }
        }

        if (backend_needs_update)
            style::endDisabled();

        if (update_global)
            backend_needs_update = true;
    }

    void ObjectTracker::renderObjectStatus()
    {
        const TrackingRuntimeState tracking_state = getTrackingRuntimeState();
        const RotatorRuntimeConfig rotator_config = getRotatorRuntimeConfig();
        bool is_satellite_tracking = false;
        {
            std::lock_guard<std::mutex> lock(general_mutex);
            is_satellite_tracking = tracking_mode == TRACKING_SATELLITE && satellite_object != nullptr;
        }

        if (ImGui::BeginTable("##trackingwidgettable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text(_("Azimuth"));
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("%.3f", tracking_state.sat_current_pos.az);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text(_("Elevation"));
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("%.3f", tracking_state.sat_current_pos.el);

            if (tracking_state.next_aos_time != 0 && tracking_state.next_los_time != 0)
            {
                double timeOffset = 0, ctime = getTime() + rotator_config.tracking_time_offset + static_cast<double>(rotator_config.time_delta_ms) / 1e3;
                if (tracking_state.next_aos_time > ctime)
                    timeOffset = tracking_state.next_aos_time - ctime;
                else
                    timeOffset = tracking_state.next_los_time - ctime;

                int hours = timeOffset / 3600;
                int minutes = fmod(timeOffset / 60, 60);
                int seconds = fmod(timeOffset, 60);

                std::string time_dis =
                    (hours < 10 ? "0" : "") + std::to_string(hours) + ":" + (minutes < 10 ? "0" : "") + std::to_string(minutes) + ":" + (seconds < 10 ? "0" : "") + std::to_string(seconds);

                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text(_("Next Event"));
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%s", time_dis.c_str());
            }

            if (is_satellite_tracking)
            {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text(_("Azimuth Rate"));
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%.2f", tracking_state.sat_current_vel.az);

                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text(_("Elevation Rate"));
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%.2f", tracking_state.sat_current_vel.el);

                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text(_("Range (km)"));
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%.2f", tracking_state.sat_current_range);
            }

            ImGui::EndTable();
        }
    }
} // namespace satdump
