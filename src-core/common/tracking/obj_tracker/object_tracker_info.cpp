#include "common/utils.h"
#include "object_tracker.h"
#include "utils/time.h"

namespace satdump
{
    nlohmann::json ObjectTracker::getStatus()
    {
        nlohmann::json v;
        const TrackingRuntimeState tracking_state = getTrackingRuntimeState();
        const RotatorState rotator_state = getRotatorState();
        const RotatorRuntimeConfig rotator_config = getRotatorRuntimeConfig();

        std::string obj_name = "None";
        bool is_satellite_tracking = false;
        {
            std::lock_guard<std::mutex> lock(general_mutex);
            if (tracking_mode == TRACKING_HORIZONS)
                obj_name = horizonsoptions[current_horizons_id].second;
            else if (tracking_mode == TRACKING_SATELLITE)
                obj_name = satoptions[current_satellite_id];
            is_satellite_tracking = tracking_mode == TRACKING_SATELLITE && satellite_object != nullptr;
        }
        v["object_name"] = obj_name;
        v["sat_current_pos"] = tracking_state.sat_current_pos;

        if (is_satellite_tracking)
        {
            v["sat_azimuth_rate"] = tracking_state.sat_current_vel.az;
            v["sat_elevation_rate"] = tracking_state.sat_current_vel.el;
            v["sat_current_range"] = tracking_state.sat_current_range;
        }

        v["next_aos_time"] = tracking_state.next_aos_time;
        v["next_los_time"] = tracking_state.next_los_time;

        double timeOffset = 0, ctime = getTime() + rotator_config.tracking_time_offset + static_cast<double>(rotator_config.time_delta_ms) / 1e3;
        if (tracking_state.next_aos_time > ctime)
            timeOffset = tracking_state.next_aos_time - ctime;
        else
            timeOffset = tracking_state.next_los_time - ctime;

        v["next_event_in"] = timeOffset;
        v["next_event_is_aos"] = tracking_state.next_aos_time > ctime;

        v["rotator_engaged"] = rotator_config.engaged;
        v["rotator_tracking"] = rotator_config.tracking;
        v["rot_current_pos"] = rotator_state.current_pos;
        v["rot_current_req_pos"] = rotator_state.req_pos;

        return v;
    }

    image::Image ObjectTracker::getPolarPlotImg(int plot_size)
    {
        const TrackingRuntimeState tracking_state = getTrackingRuntimeState();
        const RotatorState rotator_state = getRotatorState();
        const RotatorRuntimeConfig rotator_config = getRotatorRuntimeConfig();
        std::shared_ptr<rotator::RotatorHandler> handler;
        {
            std::lock_guard<std::mutex> lock(rotator_handler_mtx);
            handler = rotator_handler;
        }

        image::Image img(8, plot_size, plot_size, 3);

        // All black bg
        img.fill(0);

        // Draw the "target-like" plot with elevation rings
        float radius = 0.45;
        float radius1 = plot_size * radius * (3.0 / 9.0);
        float radius2 = plot_size * radius * (6.0 / 9.0);
        float radius3 = plot_size * radius * (9.0 / 9.0);

        std::vector<double> color_green = {0, 1, 0};
        std::vector<double> color_red = {1, 0, 0};
        std::vector<double> color_orange = {1, 165.0 / 255.0, 0};
        std::vector<double> color_cyan = {0, 237.0 / 255.0, 1};

        img.draw_circle(plot_size / 2, plot_size / 2, radius1, color_green, false);
        img.draw_circle(plot_size / 2, plot_size / 2, radius2, color_green, false);
        img.draw_circle(plot_size / 2, plot_size / 2, radius3, color_green, false);

        img.draw_line(plot_size / 2, 0, plot_size / 2, plot_size - 1, color_green);
        img.draw_line(0, plot_size / 2, plot_size - 1, plot_size / 2, color_green);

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
                point_x1 = point_x2 = plot_size / 2;
                point_y1 = point_y2 = plot_size / 2;

                point_x1 += az_el_to_plot_x(plot_size, radius, p1.az, p1.el);
                point_y1 -= az_el_to_plot_y(plot_size, radius, p1.az, p1.el);

                point_x2 += az_el_to_plot_x(plot_size, radius, p2.az, p2.el);
                point_y2 -= az_el_to_plot_y(plot_size, radius, p2.az, p2.el);

                img.draw_line(point_x1, point_y1, point_x2, point_y2, color_orange);
            }
        }

        // Draw the current satellite position
        if (tracking_state.sat_current_pos.el > 0)
        {
            float point_x = plot_size / 2;
            float point_y = plot_size / 2;

            point_x += az_el_to_plot_x(plot_size, radius, tracking_state.sat_current_pos.az, tracking_state.sat_current_pos.el);
            point_y -= az_el_to_plot_y(plot_size, radius, tracking_state.sat_current_pos.az, tracking_state.sat_current_pos.el);

            img.draw_circle(point_x, point_y, 5, color_red, true);
        }

        if (handler && handler->is_connected())
        {
            {
                float point_x = plot_size / 2;
                float point_y = plot_size / 2;

                point_x += az_el_to_plot_x(plot_size, radius, rotator_state.current_pos.az, rotator_state.current_pos.el);
                point_y -= az_el_to_plot_y(plot_size, radius, rotator_state.current_pos.az, rotator_state.current_pos.el);

                img.draw_circle(point_x, point_y, 9, color_cyan, false);
            }

            if (rotator_config.engaged)
            {
                float point_x = plot_size / 2;
                float point_y = plot_size / 2;

                point_x += az_el_to_plot_x(plot_size, radius, rotator_state.req_pos.az, rotator_state.req_pos.el);
                point_y -= az_el_to_plot_y(plot_size, radius, rotator_state.req_pos.az, rotator_state.req_pos.el);

                img.draw_line(point_x - 5, point_y, point_x - 12, point_y, color_cyan);
                img.draw_line(point_x + 5, point_y, point_x + 12, point_y, color_cyan);
                img.draw_line(point_x, point_y - 5, point_x, point_y - 12, color_cyan);
                img.draw_line(point_x, point_y + 5, point_x, point_y + 12, color_cyan);
            }
        }

        return img;
    }
} // namespace satdump
