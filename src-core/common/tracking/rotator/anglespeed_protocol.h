#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace rotator
{
    constexpr const char *ANGLESPEED_DLE = "5555";
    constexpr const char *ANGLESPEED_ETX = "\r\n";
    constexpr size_t ANGLESPEED_RX_PAYLOAD_SIZE = 22;

    struct AngleSpeedRxPacket
    {
        uint16_t state_ctrl = 0;
        float azimuth = 0.0f;
        float elevation = 0.0f;
    };

    std::string anglespeed_crc(const std::string &buf);
    std::string anglespeed_format_angle(float angle);
    std::string anglespeed_format_velocity(float velocity);
    std::string anglespeed_make_direct_packet(unsigned int seq, float az, float el, float az_vel, float el_vel);
    bool anglespeed_parse_rx_packet(const std::string &data, AngleSpeedRxPacket *packet, std::string *error = nullptr);

    bool anglespeed_has_azimuth_sensor_fail(uint16_t state_ctrl);
    bool anglespeed_has_azimuth_angle_fail(uint16_t state_ctrl);
    bool anglespeed_has_elevation_sensor_fail(uint16_t state_ctrl);
    bool anglespeed_has_elevation_angle_fail(uint16_t state_ctrl);
}
