#include "common/geodetic/geodetic_coordinates.h"
#include "coord_system_rotator.h"
#include "common/tracking/tle.h"
#include "common/utils.h"
#include "init.h"
#include "logger.h"
#include "object_tracker.h"
#include "utils/time.h"
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace satdump
{
    void ObjectTracker::backend_run()
    {
        while (backend_should_run)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));

            if (!has_tle)
                continue;

            general_mutex.lock();

            const bool trajectory_dirty = pass_trajectory_dirty.exchange(false);
            const RotatorRuntimeConfig rotator_config = getRotatorRuntimeConfig();
            const TrackingRuntimeState tracking_state = getTrackingRuntimeState();
            double current_time = getTime() + rotator_config.tracking_time_offset + static_cast<double>(rotator_config.time_delta_ms) / 1e3;

            if (tracking_mode == TRACKING_HORIZONS)
            {
                if (current_time > last_horizons_fetch_time + 3600)
                {
                    loadHorizons(current_time);
                    updateNextPass(current_time, rotator_config);
                    backend_needs_update = false;
                }

                if (horizons_data.size() > 0)
                {
                    //    size_t iter = 0;
                    //    for (size_t i = 0; i < horizons_data.size(); i++)
                    //        if (horizons_data[i].timestamp < current_time)
                    //            iter = i;

                    if (current_time > tracking_state.next_los_time || trajectory_dirty)
                        updateNextPass(current_time, rotator_config);

                    SatAzEl current_pos;
                    horizons_interpolate(current_time, &current_pos.az, &current_pos.el);
                    setCurrentTargetState(current_pos, {}, 0);
                }
            }
            else if (tracking_mode == TRACKING_SATELLITE)
            {
                if (satellite_object != nullptr)
                {
                    predict_orbit(satellite_object, &satellite_orbit, predict_to_julian_double(current_time));
                    Vector3 tilt = {rotator_config.correction_az, rotator_config.correction_el, rotator_config.correction_el_dir};
                    predict_observe_orbit_corrected(tilt, satellite_observer_station, &satellite_orbit, &satellite_observation_pos);

                    if (current_time > tracking_state.next_los_time || trajectory_dirty)
                    {
                        updateNextPass(current_time, rotator_config);
                    }

                    setCurrentTargetState(
                        {static_cast<float>(satellite_observation_pos.azimuth * RAD_TO_DEG), static_cast<float>(satellite_observation_pos.elevation * RAD_TO_DEG)},
                        {static_cast<float>(satellite_observation_pos.azimuth_rate * RAD_TO_DEG), static_cast<float>(satellite_observation_pos.elevation_rate * RAD_TO_DEG)},
                        satellite_observation_pos.range);
                }
            }

            // Update
            if (backend_needs_update)
            {
                logger->trace("Updating elements...");

                if (tracking_mode == TRACKING_HORIZONS)
                {
                    loadHorizons(current_time);
                    updateNextPass(current_time, rotator_config);
                }
                else if (tracking_mode == TRACKING_SATELLITE)
                {
                    if (satellite_object != nullptr)
                        predict_destroy_orbital_elements(satellite_object);

                    auto &reg = db_keplers->all_;
                    auto &tle = reg[current_satellite_id];

                    satellite_object = predict_parse_tle(tle.line1.c_str(), tle.line2.c_str());
                    updateNextPass(current_time, rotator_config);
                }

                backend_needs_update = false;
            }

            general_mutex.unlock();
        }
    }

    void ObjectTracker::updateNextPass(double current_time, const RotatorRuntimeConfig &config)
    {
        upcoming_passes_mtx.lock();
        logger->trace("Update pass trajectory...");

        upcoming_pass_points.clear();
        setCorrectionAzimuthRange(config.az_min, config.az_max);
        double computed_next_aos_time = 0;
        double computed_next_los_time = 0;
        SatAzEl computed_sat_next_aos_pos;
        SatAzEl computed_sat_next_los_pos;
        northbound_cross = false;
        southbound_cross = false;

        if (tracking_mode == TRACKING_HORIZONS)
        {
            if (horizons_data.size() == 0)
            {
                setNextPassState(0, 0, {}, {});
                upcoming_passes_mtx.unlock();
                return;
            }

            int iter = 0;
            for (int i = 0; i < (int)horizons_data.size(); i++)
                if (horizons_data[i].timestamp < current_time)
                    iter = i;

            if (horizons_data[iter].el > 0) // Already got AOS
            {
                computed_next_aos_time = current_time;

                for (int i = iter - 1; i >= 0; i--) // Attempt to find previous AOS
                {
                    if (horizons_data[i].el <= 0)
                    {
                        computed_next_aos_time = horizons_data[i].timestamp;
                        computed_sat_next_aos_pos.az = horizons_data[i].az;
                        computed_sat_next_aos_pos.el = 0;
                        break;
                    }
                }

                for (int i = iter; i < (int)horizons_data.size(); i++) // Find LOS
                {
                    if (horizons_data[i].el <= 0)
                    {
                        computed_next_los_time = horizons_data[i].timestamp;
                        break;
                    }
                }
            }
            else
            {
                int aos_iter = 0;
                for (int i = iter; i < (int)horizons_data.size(); i++) // Find AOS
                {
                    if (horizons_data[i].el > 0)
                    {
                        computed_next_aos_time = horizons_data[i].timestamp;
                        computed_sat_next_aos_pos.az = horizons_data[i].az;
                        computed_sat_next_aos_pos.el = 0;
                        aos_iter = i;
                        break;
                    }
                }

                if (computed_next_aos_time != 0)
                {
                    for (int i = aos_iter; i < (int)horizons_data.size(); i++) // Find LOS
                    {
                        if (horizons_data[i].el <= 0)
                        {
                            computed_next_los_time = horizons_data[i].timestamp;
                            break;
                        }
                    }
                }
            }

            if (/*is_gui &&*/ computed_next_aos_time != 0 && computed_next_los_time != 0)
            {
                double time_step = abs(computed_next_los_time - computed_next_aos_time) / 50.0;

                for (double ctime = computed_next_aos_time; ctime <= computed_next_los_time; ctime += time_step)
                {
                    int iter = 0;
                    for (int i = 0; i < (int)horizons_data.size(); i++)
                        if (horizons_data[i].timestamp < ctime)
                            iter = i;

                    upcoming_pass_points.push_back({horizons_data[iter].az, horizons_data[iter].el});
                }
            }
        }
        else if (tracking_mode == TRACKING_SATELLITE)
        {
            if (predict_is_geosynchronous(satellite_object))
            {
                computed_next_aos_time = 0;
                computed_next_los_time = DBL_MAX;
                setCorrectionAzimuthRange(config.az_min, config.az_max);
                setNextPassState(0, DBL_MAX, {}, {});
                upcoming_passes_mtx.unlock();
                return;
            }

            // Get next LOS
            predict_observation next_aos, next_los;
            next_aos = next_los = predict_next_los(satellite_observer_station, satellite_object, predict_to_julian_double(current_time));

            // Calculate the AOS before that LOS
            computed_next_aos_time = computed_next_los_time = predict_from_julian(next_los.time);
            do
            {
                next_aos = predict_next_aos(satellite_observer_station, satellite_object, predict_to_julian_double(computed_next_aos_time));
                computed_next_aos_time -= 10;
            } while (predict_from_julian(next_aos.time) >= computed_next_los_time);

            computed_next_los_time = predict_from_julian(next_los.time);
            computed_next_aos_time = predict_from_julian(next_aos.time);

            Vector3 tilt = {config.correction_az, config.correction_el, config.correction_el_dir};
            predict_position satellite_orbit_aos;
            predict_observation corrected_aos;
            predict_orbit(satellite_object, &satellite_orbit_aos, next_aos.time);
            predict_observe_orbit_corrected(tilt, satellite_observer_station, &satellite_orbit_aos, &corrected_aos);

            predict_position satellite_orbit_los;
            predict_observation corrected_los;
            predict_orbit(satellite_object, &satellite_orbit_los, next_los.time);
            predict_observe_orbit_corrected(tilt, satellite_observer_station, &satellite_orbit_los, &corrected_los);

            computed_sat_next_aos_pos.az = corrected_aos.azimuth * RAD_TO_DEG;
            computed_sat_next_aos_pos.el = corrected_aos.elevation * RAD_TO_DEG;
            computed_sat_next_los_pos.az = corrected_los.azimuth * RAD_TO_DEG;
            computed_sat_next_los_pos.el = corrected_los.elevation * RAD_TO_DEG;

            if (config.meridian_flip_correction)
            {
                northbound_cross = false;
                southbound_cross = false;
            }

            if (true) //(is_gui)
            {
                // Calculate a few points during the pass
                predict_position satellite_orbit2;
                predict_observation observation_pos2;

                double time_step = abs(computed_next_los_time - computed_next_aos_time) / 50.0;

                for (double ctime = computed_next_aos_time; ctime <= computed_next_los_time; ctime += time_step)
                {
                    predict_orbit(satellite_object, &satellite_orbit2, predict_to_julian_double(ctime));
                    predict_observe_orbit_corrected(tilt, satellite_observer_station, &satellite_orbit2, &observation_pos2);
                    upcoming_pass_points.push_back({float(observation_pos2.azimuth * RAD_TO_DEG), float(observation_pos2.elevation * RAD_TO_DEG)});
                }
            }
        }

        if (config.meridian_flip_correction)
        {
            const float limitsMinDeg = static_cast<float>(config.az_min) - config.az_delta;
            const float limitsMaxDeg = static_cast<float>(config.az_max) - config.az_delta;

            if (upcoming_pass_points.empty() || limitsMaxDeg <= limitsMinDeg)
            {
                setNextPassState(computed_next_aos_time, computed_next_los_time, computed_sat_next_aos_pos, computed_sat_next_los_pos);
                upcoming_passes_mtx.unlock();
                return;
            }

            SatAzEl *prevPoint = nullptr;
            for (auto &point : upcoming_pass_points)
            {
                while (point.az < 0)
                    point.az += 360.0f;
                while (point.az >= 360.0f)
                    point.az -= 360.0f;

                if (prevPoint == nullptr)
                {
                    prevPoint = &point;
                    continue;
                }

                const float prevWrapped = std::fmod(prevPoint->az, 360.0f);
                const int prevTurns = static_cast<int>(std::floor(prevPoint->az / 360.0f));
                const float rawDelta = point.az - prevWrapped;
                const float offsets[] = {0.0f, 360.0f, -360.0f, 720.0f, -720.0f};

                float bestOffset = offsets[0];
                float bestDelta = std::abs(rawDelta + bestOffset);
                for (float offset : offsets)
                {
                    const float delta = std::abs(rawDelta + offset);
                    if (delta < bestDelta)
                    {
                        bestDelta = delta;
                        bestOffset = offset;
                    }
                }

                point.az += bestOffset + prevTurns * 360.0f;
                prevPoint = &point;
            }

            float minAzimuth = upcoming_pass_points.front().az;
            float maxAzimuth = upcoming_pass_points.front().az;
            for (const auto &point : upcoming_pass_points)
            {
                minAzimuth = std::min(minAzimuth, point.az);
                maxAzimuth = std::max(maxAzimuth, point.az);
            }

            if ((maxAzimuth - minAzimuth) > (limitsMaxDeg - limitsMinDeg))
            {
                logger->error("Difference in trajectory angles is bigger than antenna limits %.2f > %.2f", maxAzimuth - minAzimuth, limitsMaxDeg - limitsMinDeg);
                setNextPassState(computed_next_aos_time, computed_next_los_time, computed_sat_next_aos_pos, computed_sat_next_los_pos);
                upcoming_passes_mtx.unlock();
                return;
            }

            const int minShift = static_cast<int>(std::ceil((limitsMinDeg - minAzimuth) / 360.0f));
            const int maxShift = static_cast<int>(std::floor((limitsMaxDeg - maxAzimuth) / 360.0f));
            if (minShift > maxShift)
            {
                logger->error("Cannot fit trajectory azimuth range %.2f..%.2f into rotator limits %.2f..%.2f", minAzimuth, maxAzimuth, limitsMinDeg, limitsMaxDeg);
                setNextPassState(computed_next_aos_time, computed_next_los_time, computed_sat_next_aos_pos, computed_sat_next_los_pos);
                upcoming_passes_mtx.unlock();
                return;
            }

            int selectedShift = 0;
            if (selectedShift < minShift)
                selectedShift = minShift;
            if (selectedShift > maxShift)
                selectedShift = maxShift;

            if (selectedShift != 0)
            {
                for (auto &point : upcoming_pass_points)
                    point.az += selectedShift * 360.0f;
                minAzimuth += selectedShift * 360.0f;
                maxAzimuth += selectedShift * 360.0f;
            }

            setCorrectionAzimuthRange(minAzimuth, maxAzimuth);
        }

        setNextPassState(computed_next_aos_time, computed_next_los_time, computed_sat_next_aos_pos, computed_sat_next_los_pos);
        upcoming_passes_mtx.unlock();
    }
} // namespace satdump
