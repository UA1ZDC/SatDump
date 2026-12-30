#include "common/tracking/rotator/anglespeed_protocol.h"

#include <cmath>
#include <exception>
#include <iostream>
#include <locale>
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

    void testLrcIgnoresNumericGrouping()
    {
        struct GroupEveryDigit : std::numpunct<char>
        {
            std::string do_grouping() const override { return "\1"; }
        };
        const auto previous = std::locale::global(std::locale(std::locale::classic(), new GroupEveryDigit));
        const auto lrc = rotator::anglespeed_crc("A");
        std::locale::global(previous);
        requireEqual("LRC under grouped locale", lrc, "BF");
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
        requireTrue("TX wire size", packet.size() == 42);
        requireEqual("packet LRC", packet.substr(4 + expected_payload.size(), 2), "5F");
    }

    void testTxLeadingZeroLrc()
    {
        // Sequence 98 has a payload byte sum of 1792 (7 * 256).
        // Each successive sequence below reduces the ASCII sum by one.
        const unsigned int sequences[] = {98, 97, 96, 95, 94, 93, 92, 91, 90, 8, 7, 6, 5, 4, 3, 2};
        const char *expected[] = {"00", "01", "02", "03", "04", "05", "06", "07",
                                  "08", "09", "0A", "0B", "0C", "0D", "0E", "0F"};
        for (size_t i = 0; i < 16; ++i)
        {
            const auto packet = rotator::anglespeed_make_direct_packet(sequences[i], 199.99f, 89.99f, 0.999f, 0.999f);
            requireTrue("TX wire size with leading zero", packet.size() == 42);
            requireEqual("TX LRC and CRLF", packet.substr(38), std::string(expected[i]) + "\r\n");
        }
    }

    void testRxPacketParsing()
    {
        const std::string packet = "555507F000+00125-00450ABCD70\r\n";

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

    void testRxHexStatus()
    {
        const auto check = [](const std::string &packet, uint16_t status)
        {
            rotator::AngleSpeedRxPacket parsed;
            requireTrue("RX wire size", packet.size() == 30);
            requireTrue("RX accepts hex status", rotator::anglespeed_parse_rx_packet(packet, &parsed));
            requireTrue("RX keeps all status bits", parsed.state_ctrl == status);
        };
        check("555507000C+00125-00450ABCD73\r\n", 0x000C);
        check("555507C003+00125-00450ABCD70\r\n", 0xC003);
    }

    void testRxPacketRejectsBadCrc()
    {
        const std::string packet = "555507C003+00125-00450ABCD71\r\n"; // Correct LRC is 70.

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
        testLrcIgnoresNumericGrouping();
        testAngleFormatting();
        testVelocityFormatting();
        testDirectPacket();
        testTxLeadingZeroLrc();
        testRxPacketParsing();
        testRxHexStatus();
        testRxPacketRejectsBadCrc();
    }
    catch (const std::exception &e)
    {
        std::cerr << "anglespeed_protocol_test failed: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
