#include "anglespeed_protocol.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <regex>
#include <sstream>

namespace rotator
{
    namespace
    {
        std::string uppercase(std::string value)
        {
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c)
                           { return static_cast<char>(std::toupper(c)); });
            return value;
        }
    }

    std::string anglespeed_crc(const std::string &buf)
    {
        unsigned char sum = 0;
        for (char c : buf)
            sum += static_cast<unsigned char>(c);

        const unsigned int crc = (0x100u - static_cast<unsigned int>(sum)) & 0xFFu;

        // The wire LRC is always two ASCII digits, even under a grouped numeric locale.
        constexpr char hex[] = "0123456789ABCDEF";
        return {hex[crc >> 4], hex[crc & 0x0F]};
    }

    std::string anglespeed_format_angle(float angle)
    {
        float v = std::max(-999.99f, std::min(angle, 999.99f));
        char sign = (v >= 0) ? '+' : '-';
        int valX100 = static_cast<int>(std::abs(v) * 100);

        std::stringstream ss;
        ss << sign << std::setfill('0') << std::setw(5) << valX100;
        return ss.str();
    }

    std::string anglespeed_format_velocity(float velocity)
    {
        float v = std::max(-99.999f, std::min(velocity, 99.999f));
        char sign = (v >= 0) ? '+' : '-';
        int valX1000 = static_cast<int>(std::abs(v) * 1000);

        std::stringstream ss;
        ss << sign << std::setfill('0') << std::setw(5) << valX1000;
        return ss.str();
    }

    std::string anglespeed_make_direct_packet(unsigned int seq, float az, float el, float az_vel, float el_vel)
    {
        std::stringstream payload;
        payload << std::setfill('0') << std::setw(2) << (seq % 100);
        payload << std::setfill('0') << std::setw(2) << 1;
        payload << "T00000";
        payload << anglespeed_format_angle(az);
        payload << anglespeed_format_angle(el);
        payload << anglespeed_format_velocity(az_vel);
        payload << anglespeed_format_velocity(el_vel);

        const std::string payload_str = payload.str();
        return std::string(ANGLESPEED_DLE) + payload_str + anglespeed_crc(payload_str) + ANGLESPEED_ETX;
    }

    bool anglespeed_parse_rx_packet(const std::string &data, AngleSpeedRxPacket *packet, std::string *error)
    {
        static const std::regex pattern("^([0-9]{4})([0-9]{2})([0-9A-Fa-f]{4})([+-][0-9]{5})([+-][0-9]{5})([0-9A-Fa-f]{4})([0-9A-Fa-f]{2})(?:\\r?\\n)?$");

        std::smatch matches;
        if (!std::regex_match(data, matches, pattern))
        {
            if (error)
                *error = "Message format is wrong";
            return false;
        }

        if (matches[1] != ANGLESPEED_DLE)
        {
            if (error)
                *error = "Invalid packet beginning";
            return false;
        }

        const std::string payload = matches[2].str() + matches[3].str() + matches[4].str() + matches[5].str() + matches[6].str();
        if (payload.size() != ANGLESPEED_RX_PAYLOAD_SIZE)
        {
            if (error)
                *error = "Invalid payload size";
            return false;
        }

        const std::string received_crc = uppercase(matches[7].str());
        if (received_crc != anglespeed_crc(payload))
        {
            if (error)
                *error = "Invalid CRC";
            return false;
        }

        if (packet)
        {
            packet->state_ctrl = static_cast<uint16_t>(std::stoi(matches[3].str(), nullptr, 16));
            packet->azimuth = std::stof(matches[4].str()) * 0.01f;
            packet->elevation = std::stof(matches[5].str()) * 0.01f;
        }

        return true;
    }

    bool anglespeed_has_azimuth_sensor_fail(uint16_t state_ctrl)
    {
        return (state_ctrl & 0x8000) != 0;
    }

    bool anglespeed_has_azimuth_angle_fail(uint16_t state_ctrl)
    {
        return (state_ctrl & 0x4000) != 0;
    }

    bool anglespeed_has_elevation_sensor_fail(uint16_t state_ctrl)
    {
        return (state_ctrl & 0x2000) != 0;
    }

    bool anglespeed_has_elevation_angle_fail(uint16_t state_ctrl)
    {
        return (state_ctrl & 0x1000) != 0;
    }
}
