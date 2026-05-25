#include "common/tracking/rotator/anglespeed_protocol.h"

#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    void requireEqual(const std::string &name, const std::string &actual, const std::string &expected)
    {
        if (actual != expected)
            throw std::runtime_error(name + " expected '" + expected + "', got '" + actual + "'");
    }

    void requireTrue(const std::string &name, bool value)
    {
        if (!value)
            throw std::runtime_error(name);
    }

    void requireNear(const std::string &name, float actual, float expected, float tolerance)
    {
        if (std::abs(actual - expected) > tolerance)
            throw std::runtime_error(name + " expected '" + std::to_string(expected) + "', got '" + std::to_string(actual) + "'");
    }

    void testCrcIsOneByteTwosComplement()
    {
        requireEqual("crc empty", rotator::anglespeed_crc(""), "00");
        requireEqual("crc single byte", rotator::anglespeed_crc(std::string(1, '\x01')), "FF");
        requireEqual("crc ascii", rotator::anglespeed_crc("A"), "BF");
    }

    void testAngleFormatting()
    {
        requireEqual("positive angle", rotator::anglespeed_format_angle(12.34f), "+01234");
        requireEqual("negative angle", rotator::anglespeed_format_angle(-0.25f), "-00025");
        requireEqual("angle upper clamp", rotator::anglespeed_format_angle(1200.0f), "+99999");
        requireEqual("angle lower clamp", rotator::anglespeed_format_angle(-1200.0f), "-99999");
    }

    void testVelocityFormatting()
    {
        requireEqual("positive velocity", rotator::anglespeed_format_velocity(7.125f), "+07125");
        requireEqual("negative velocity", rotator::anglespeed_format_velocity(-0.125f), "-00125");
        requireEqual("velocity upper clamp", rotator::anglespeed_format_velocity(120.0f), "+99999");
        requireEqual("velocity lower clamp", rotator::anglespeed_format_velocity(-120.0f), "-99999");
    }

    void testDirectPacket()
    {
        const std::string expected_payload = "0701T00000+00125-00450+07500-00125";
        const std::string packet = rotator::anglespeed_make_direct_packet(107, 1.25f, -4.5f, 7.5f, -0.125f);

        requireTrue("packet begins with DLE", packet.rfind(rotator::ANGLESPEED_DLE, 0) == 0);
        requireTrue("packet ends with ETX", packet.size() >= 2 && packet.substr(packet.size() - 2) == rotator::ANGLESPEED_ETX);
        requireEqual("packet payload", packet.substr(4, expected_payload.size()), expected_payload);
        requireEqual("packet crc", packet.substr(4 + expected_payload.size(), 2), rotator::anglespeed_crc(expected_payload));
    }

    void testRxPacketParsing()
    {
        const std::string payload = "07F000+00125-00450ABCD";
        const std::string packet = std::string(rotator::ANGLESPEED_DLE) + payload + rotator::anglespeed_crc(payload) + rotator::ANGLESPEED_ETX;

        rotator::AngleSpeedRxPacket parsed;
        std::string error;
        requireTrue("rx parser accepts valid packet", rotator::anglespeed_parse_rx_packet(packet, &parsed, &error));
        requireTrue("rx state az sensor", rotator::anglespeed_has_azimuth_sensor_fail(parsed.state_ctrl));
        requireTrue("rx state az angle", rotator::anglespeed_has_azimuth_angle_fail(parsed.state_ctrl));
        requireTrue("rx state el sensor", rotator::anglespeed_has_elevation_sensor_fail(parsed.state_ctrl));
        requireTrue("rx state el angle", rotator::anglespeed_has_elevation_angle_fail(parsed.state_ctrl));
        requireNear("rx azimuth", parsed.azimuth, 1.25f, 1e-6f);
        requireNear("rx elevation", parsed.elevation, -4.5f, 1e-6f);
    }

    void testRxPacketRejectsBadCrc()
    {
        const std::string payload = "070000+00125-00450ABCD";
        const std::string packet = std::string(rotator::ANGLESPEED_DLE) + payload + "00" + rotator::ANGLESPEED_ETX;

        rotator::AngleSpeedRxPacket parsed;
        std::string error;
        requireTrue("rx parser rejects bad crc", !rotator::anglespeed_parse_rx_packet(packet, &parsed, &error));
        requireEqual("bad crc error", error, "Invalid CRC");
    }
}

int main()
{
    try
    {
        testCrcIsOneByteTwosComplement();
        testAngleFormatting();
        testVelocityFormatting();
        testDirectPacket();
        testRxPacketParsing();
        testRxPacketRejectsBadCrc();
    }
    catch (const std::exception &e)
    {
        std::cerr << "anglespeed_protocol_test failed: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
