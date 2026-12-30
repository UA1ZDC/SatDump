#include "object_tracker.h"
#include "common/geodetic/geodetic_coordinates.h"
#include "common/utils.h"
#include "logger.h"
#include "common/tracking/tle.h"
#include <cfloat>
#include <algorithm>
#include "imgui/imgui.h"
#include "core/style.h"
#include "utils/time.h"

#include "common/widgets/azel_input.h"
#include "common/widgets/stepped_slider.h"

namespace satdump
{
    static constexpr float ROTATOR_HOT_OFFSET_LIMIT_DEG = 0.5f;
    static constexpr float ROTATOR_HOT_OFFSET_STEP_DEG = 0.01f;

    ObjectTracker::RotatorRuntimeConfig ObjectTracker::getRotatorRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(rotator_config_mtx);

        RotatorRuntimeConfig config;
        config.engaged = rotator_engaged;
        config.tracking = rotator_tracking;
        config.park_while_idle = rotator_park_while_idle;
        config.rounding = rotator_rounding;
        config.decimal_multiplier = rotator_decimal_multiplier;
        config.park_position = rotator_park_position;
        config.unpark_at_minus = rotator_unpark_at_minus;
        config.meridian_flip_correction = meridian_flip_correction;
        config.az_min = rotator_az_min;
        config.az_max = rotator_az_max;
        config.min_correction_azimuth = min_correction_azimuth;
        config.max_correction_azimuth = max_correction_azimuth;
        config.az_delta = az_delta;
        config.el_delta = el_delta;
        config.time_delta_ms = rotator_time_delta_ms;
        config.update_period = rotator_update_period;
        config.tracking_time_offset = tracking_time_offset;
        config.correction_az = rotator_correction_az;
        config.correction_el = rotator_correction_el;
        config.correction_el_dir = rotator_correction_el_dir;
        return config;
    }

    void ObjectTracker::setCorrectionAzimuthRange(float min_azimuth, float max_azimuth)
    {
        std::lock_guard<std::mutex> lock(rotator_config_mtx);
        min_correction_azimuth = min_azimuth;
        max_correction_azimuth = max_azimuth;
    }

    ObjectTracker::TrackingRuntimeState ObjectTracker::getTrackingRuntimeState()
    {
        std::lock_guard<std::mutex> lock(runtime_state_mtx);

        TrackingRuntimeState state;
        state.sat_current_pos = sat_current_pos;
        state.sat_current_vel = sat_current_vel;
        state.sat_current_range = sat_current_range;
        state.next_aos_time = next_aos_time;
        state.next_los_time = next_los_time;
        state.sat_next_aos_pos = sat_next_aos_pos;
        state.sat_next_los_pos = sat_next_los_pos;
        return state;
    }

    void ObjectTracker::setCurrentTargetState(const SatAzEl &pos, const SatAzEl &vel, double range)
    {
        std::lock_guard<std::mutex> lock(runtime_state_mtx);
        sat_current_pos = pos;
        sat_current_vel = vel;
        sat_current_range = range;
    }

    void ObjectTracker::setNextPassState(double aos_time, double los_time, const SatAzEl &aos_pos, const SatAzEl &los_pos)
    {
        std::lock_guard<std::mutex> lock(runtime_state_mtx);
        next_aos_time = aos_time;
        next_los_time = los_time;
        sat_next_aos_pos = aos_pos;
        sat_next_los_pos = los_pos;
    }

    ObjectTracker::RotatorState ObjectTracker::getRotatorState()
    {
        std::lock_guard<std::mutex> lock(runtime_state_mtx);

        RotatorState state;
        state.current_pos = rot_current_pos;
        state.req_pos = rot_current_req_pos;
        state.reqlast_pos = rot_current_reqlast_pos;
        state.req_vel = rot_current_req_vel;
        state.reqlast_vel = rot_current_reqlast_vel;
        return state;
    }

    void ObjectTracker::setRotatorCurrentPos(const SatAzEl &pos)
    {
        std::lock_guard<std::mutex> lock(runtime_state_mtx);
        rot_current_pos = pos;
    }

    void ObjectTracker::setRotatorRequestState(const SatAzEl &req_pos, const SatAzEl &req_vel, bool update_last)
    {
        std::lock_guard<std::mutex> lock(runtime_state_mtx);
        rot_current_req_pos = req_pos;
        rot_current_req_vel = req_vel;
        if (update_last)
        {
            rot_current_reqlast_pos = req_pos;
            rot_current_reqlast_vel = req_vel;
        }
    }

    void ObjectTracker::setManualRotatorRequest(const SatAzEl &req_pos)
    {
        std::lock_guard<std::mutex> lock(runtime_state_mtx);
        rot_current_req_pos = req_pos;
    }

    void ObjectTracker::rotatorth_run()
    {
        while (rotatorth_should_run)
        {
            const RotatorRuntimeConfig config = getRotatorRuntimeConfig();
            const TrackingRuntimeState tracking_state = getTrackingRuntimeState();
            const RotatorState rotator_state = getRotatorState();
            const double tracker_time = getTime() + config.tracking_time_offset + static_cast<double>(config.time_delta_ms) / 1e3;

            std::shared_ptr<rotator::RotatorHandler> handler;
            {
                std::lock_guard<std::mutex> lock(rotator_handler_mtx);
                handler = rotator_handler;
            }

            if (handler && handler->is_connected())
            {
                // logger->info("Rot update!");

                handler->service();

                SatAzEl current_pos;
                if (handler->get_pos(&current_pos.az, &current_pos.el) == rotator::ROT_ERROR_OK)
                    setRotatorCurrentPos(current_pos);
                else
                    logger->error("Error getting rotator position!");

                SatAzEl req_pos = rotator_state.req_pos;
                SatAzEl req_vel;

                if (config.engaged)
                {
                    if (config.tracking)
                    {
                        if (tracking_state.sat_current_pos.el > 0)
                        {
                            if (!config.rounding)
                            {
                                req_pos.az = tracking_state.sat_current_pos.az;
                                req_pos.el = tracking_state.sat_current_pos.el;
                            }
                            else
                            {
                                req_pos.az = (round(tracking_state.sat_current_pos.az * config.decimal_multiplier)) / config.decimal_multiplier;
                                req_pos.el = (round(tracking_state.sat_current_pos.el * config.decimal_multiplier)) / config.decimal_multiplier;
                            }
                            req_vel.az = tracking_state.sat_current_vel.az;
                            req_vel.el = tracking_state.sat_current_vel.el;
                            req_pos.az = correctRotatorAzimuth(req_pos.az, config);
                            req_pos.el = correctRotatorElevation(req_pos.el, config);
                        }
                        else if (config.park_while_idle)
                        {
                            if (tracker_time + config.unpark_at_minus > tracking_state.next_aos_time)
                            {
                                req_pos.az = tracking_state.sat_next_aos_pos.az;
                                req_pos.el = tracking_state.sat_next_aos_pos.el;
                                req_pos.az = correctRotatorAzimuth(req_pos.az, config);
                                req_pos.el = correctRotatorElevation(req_pos.el, config);
                            }
                            else
                            {
                                req_pos.az = config.park_position.az;
                                req_pos.el = config.park_position.el;
                            }
                        }
                        else
                        {
                            req_pos.az = tracking_state.sat_next_aos_pos.az;
                            req_pos.el = tracking_state.sat_next_aos_pos.el;
                            req_pos.az = correctRotatorAzimuth(req_pos.az, config);
                            req_pos.el = correctRotatorElevation(req_pos.el, config);
                        }
                    }

                    // if (rot_current_req_pos.el < 0)
                    //     rot_current_req_pos.el = 0;

                    req_pos.az = std::clamp(req_pos.az, static_cast<float>(config.az_min), static_cast<float>(config.az_max));
                    req_pos.el = std::clamp(req_pos.el, 0.0f, 110.0f);

                    if (rotator_state.reqlast_pos.az != req_pos.az || rotator_state.reqlast_pos.el != req_pos.el ||
                        rotator_state.reqlast_vel.az != req_vel.az || rotator_state.reqlast_vel.el != req_vel.el)
                    {
                        if (handler->set_pos(req_pos.az, req_pos.el, req_vel.az, req_vel.el) != rotator::ROT_ERROR_OK)
                        {
                            logger->error("Error setting rotator position %f %f!", req_pos.az, req_pos.el);
                            setRotatorRequestState(req_pos, req_vel, false);
                        }
                        else
                        {
                            setRotatorRequestState(req_pos, req_vel, true);
                        }
                    }
                    else
                    {
                        setRotatorRequestState(req_pos, req_vel, false);
                    }

                    notifyRotatorTargetPosUpdated(req_pos.az, req_pos.el);
                }

                std::this_thread::sleep_for(std::chrono::milliseconds(uint64_t(std::max(0.01, config.update_period) * 1e3)));
            }
            else
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    }

    float ObjectTracker::correctRotatorAzimuth(const float az, const RotatorRuntimeConfig &config)
    {
        float desired_az = az;
        if (config.meridian_flip_correction && config.az_max > config.az_min)
        {
            while (desired_az > config.max_correction_azimuth)
                desired_az -= 360.0f;
            while (desired_az < config.min_correction_azimuth)
                desired_az += 360.0f;
        }
        return desired_az + config.az_delta;
    }

    float ObjectTracker::correctRotatorElevation(const float el, const RotatorRuntimeConfig &config)
    {
        return el + config.el_delta;
    }

    void ObjectTracker::renderRotatorStatus()
    {
        std::shared_ptr<rotator::RotatorHandler> handler;
        {
            std::lock_guard<std::mutex> lock(rotator_handler_mtx);
            handler = rotator_handler;
        }

        if (!handler)
            return;

        bool tracking = false;
        {
            std::lock_guard<std::mutex> lock(rotator_config_mtx);
            tracking = rotator_tracking;
        }
        RotatorState rotator_state = getRotatorState();

        if (ImGui::BeginTable("##trackingwidgettable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("Rotator Az");
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("Rotator El");

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            bool request_changed = ::widgets::AzElInput("##reqaz", &rotator_state.req_pos.az, !tracking);
            ImGui::TableSetColumnIndex(1);
            request_changed |= ::widgets::AzElInput("##reqel", &rotator_state.req_pos.el, !tracking);

            bool arrowkeys_enable = false;
            double arrowkeys_increment = 0.0;
            {
                std::lock_guard<std::mutex> lock(rotator_config_mtx);
                arrowkeys_enable = rotator_arrowkeys_enable;
                arrowkeys_increment = rotator_arrowkeys_increment;
            }

            if (arrowkeys_enable && !tracking)
            {
                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
                {
                    rotator_state.req_pos.el -= arrowkeys_increment;
                    request_changed = true;
                }
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
                {
                    rotator_state.req_pos.el += arrowkeys_increment;
                    request_changed = true;
                }
                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
                {
                    rotator_state.req_pos.az += arrowkeys_increment;
                    request_changed = true;
                }
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
                {
                    rotator_state.req_pos.az -= arrowkeys_increment;
                    request_changed = true;
                }
            }
            if (request_changed)
                setManualRotatorRequest(rotator_state.req_pos);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ::widgets::AzElInput("##curaz", &rotator_state.current_pos.az, false);
            ImGui::TableSetColumnIndex(1);
            ::widgets::AzElInput("##curel", &rotator_state.current_pos.el, false);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ::widgets::AzElInput("##velaz", &rotator_state.req_vel.az, false);
            ImGui::TableSetColumnIndex(1);
            ::widgets::AzElInput("##velel", &rotator_state.req_vel.el, false);

            ImGui::EndTable();
        }

        {
            std::lock_guard<std::mutex> lock(rotator_config_mtx);
            ImGui::Checkbox("Engage", &rotator_engaged);
            ImGui::SameLine();
            ImGui::Checkbox("Track", &rotator_tracking);
        }
    }

    void ObjectTracker::renderRotatorConfig()
    {
        std::lock_guard<std::mutex> lock(rotator_config_mtx);

        bool correction_changed = false;
        correction_changed |= ImGui::InputDouble("Update Period (s)", &rotator_update_period);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        correction_changed |= ImGui::Checkbox("Meridian flip correction", &meridian_flip_correction);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("By enabling this setting, you can allow your rotator to go beyond the default 0-360° azimuth range");

        correction_changed |= ImGui::InputInt("Minimum Azimuth", &rotator_az_min);
        correction_changed |= ImGui::InputInt("Maximum Azimuth", &rotator_az_max);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        correction_changed |= widgets::SteppedSliderFloat("Azimuth delta (deg)", &az_delta,
                                                          -ROTATOR_HOT_OFFSET_LIMIT_DEG,
                                                          ROTATOR_HOT_OFFSET_LIMIT_DEG,
                                                          ROTATOR_HOT_OFFSET_STEP_DEG,
                                                          "%.2f deg",
                                                          ImGuiSliderFlags_AlwaysClamp);
        correction_changed |= widgets::SteppedSliderFloat("Elevation delta (deg)", &el_delta,
                                                          -ROTATOR_HOT_OFFSET_LIMIT_DEG,
                                                          ROTATOR_HOT_OFFSET_LIMIT_DEG,
                                                          ROTATOR_HOT_OFFSET_STEP_DEG,
                                                          "%.2f deg",
                                                          ImGuiSliderFlags_AlwaysClamp);
        correction_changed |= widgets::SteppedSliderFloat("Time Delta", &rotator_time_delta_ms, -500, 500, 10, "%.1f ms");

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        correction_changed |= ImGui::InputDouble("Azimuth Angle##Azimuth Angle", &rotator_correction_az);
        correction_changed |= ImGui::InputDouble("Tilt Angle##Tilt Angle", &rotator_correction_el);
        correction_changed |= ImGui::InputDouble("Tilt Direction##Tilt Direction", &rotator_correction_el_dir);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::Checkbox("Park while idle", &rotator_park_while_idle);

        if (rotator_park_while_idle)
        {
            ImGui::InputFloat("Park Az##Rot Az", &rotator_park_position.az);
            ImGui::InputFloat("Park El##Rot El", &rotator_park_position.el);
            ImGui::InputDouble("Unpark Time##Rot Unpark Time", &rotator_unpark_at_minus);
        }

        ImGui::Checkbox("AZ EL Decimal rounding", &rotator_rounding);

        if (rotator_rounding && ImGui::InputInt("Decimal Place Precision", &rotator_decimal_precision, 1, 3))
        {
            if (rotator_decimal_precision > 3)
                rotator_decimal_precision = 3;
            else if (rotator_decimal_precision <= 0)
                rotator_decimal_precision = 1;
            rotator_decimal_multiplier = pow(10, rotator_decimal_precision);
        }

        ImGui::Checkbox("Arrow Keys Control", &rotator_arrowkeys_enable);
        if (rotator_arrowkeys_enable)
            ImGui::InputDouble("Arrow Keys Control Increment", &rotator_arrowkeys_increment);

        correction_changed |= ImGui::InputDouble("Time Offset", &tracking_time_offset);

        if (correction_changed)
            pass_trajectory_dirty.store(true);
    }

    nlohmann::json ObjectTracker::getRotatorConfig()
    {
        std::lock_guard<std::mutex> lock(rotator_config_mtx);

        nlohmann::json v;
        v["update_period"] = rotator_update_period;
        v["park_while_idle"] = rotator_park_while_idle;
        v["park_position"] = rotator_park_position;
        v["unpark_at_minus"] = rotator_unpark_at_minus;
        v["rounding"] = rotator_rounding;
        v["rounding_decimal_places"] = rotator_decimal_precision;
        v["meridian_flip_correction"] = meridian_flip_correction;
        v["rotator_az_min"] = rotator_az_min;
        v["rotator_az_max"] = rotator_az_max;
        v["rotator_arrowkeys_enable"] = rotator_arrowkeys_enable;
        v["tracking_time_offset"] = tracking_time_offset;
        v["rotator_correction_az"] = rotator_correction_az;
        v["rotator_correction_el"] = rotator_correction_el;
        v["rotator_correction_el_dir"] = rotator_correction_el_dir;
        v["az_delta"] = az_delta;
        v["el_delta"] = el_delta;
        v["rotator_time_delta_ms"] = rotator_time_delta_ms;
        return v;
    }

    void ObjectTracker::setRotatorConfig(nlohmann::json v)
    {
        std::lock_guard<std::mutex> lock(rotator_config_mtx);

        rotator_update_period = getValueOrDefault(v["update_period"], rotator_update_period);
        rotator_park_while_idle = getValueOrDefault(v["park_while_idle"], rotator_park_while_idle);
        rotator_park_position = getValueOrDefault(v["park_position"], rotator_park_position);
        rotator_unpark_at_minus = getValueOrDefault(v["unpark_at_minus"], rotator_unpark_at_minus);
        rotator_rounding = getValueOrDefault(v["rounding"], rotator_rounding);
        rotator_decimal_precision = getValueOrDefault(v["rounding_decimal_places"], rotator_decimal_precision);
        rotator_decimal_multiplier = pow(10, rotator_decimal_precision);
        meridian_flip_correction = getValueOrDefault(v["meridian_flip_correction"], meridian_flip_correction);
        rotator_az_min = getValueOrDefault(v["rotator_az_min"], rotator_az_min);
        rotator_az_max = getValueOrDefault(v["rotator_az_max"], rotator_az_max);
        rotator_arrowkeys_enable = getValueOrDefault(v["rotator_arrowkeys_enable"], rotator_arrowkeys_enable);
        tracking_time_offset = getValueOrDefault(v["tracking_time_offset"], tracking_time_offset);
        rotator_correction_az = getValueOrDefault(v["rotator_correction_az"], rotator_correction_az);
        rotator_correction_el = getValueOrDefault(v["rotator_correction_el"], rotator_correction_el);
        rotator_correction_el_dir = getValueOrDefault(v["rotator_correction_el_dir"], rotator_correction_el_dir);
        az_delta = std::clamp(getValueOrDefault(v["az_delta"], 0.0f),
                              -ROTATOR_HOT_OFFSET_LIMIT_DEG,
                              ROTATOR_HOT_OFFSET_LIMIT_DEG);
        el_delta = std::clamp(getValueOrDefault(v["el_delta"], 0.0f),
                              -ROTATOR_HOT_OFFSET_LIMIT_DEG,
                              ROTATOR_HOT_OFFSET_LIMIT_DEG);
        rotator_time_delta_ms = getValueOrDefault(v["rotator_time_delta_ms"], rotator_time_delta_ms);
        pass_trajectory_dirty.store(true);
    }
}
