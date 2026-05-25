#include "common/tracking/rotator/anglespeed_handler.h"
#include "common/tracking/rotator/anglespeed_protocol.h"
#include "logger.h"

#include <cmath>
#include <chrono>
#include <exception>
#include <fcntl.h>
#include <iostream>
#include <pty.h>
#include <stdexcept>
#include <string>
#include <termios.h>
#include <thread>
#include <unistd.h>

namespace
{
    class PseudoTerminal
    {
    public:
        int master_fd = -1;
        int slave_fd = -1;
        std::string slave_name;

        PseudoTerminal()
        {
            char name[256] = {};
            if (openpty(&master_fd, &slave_fd, name, nullptr, nullptr) != 0)
                throw std::runtime_error("openpty failed");
            slave_name = name;
            setRaw(master_fd);
            setRaw(slave_fd);
        }

        ~PseudoTerminal()
        {
            if (master_fd >= 0)
                close(master_fd);
            if (slave_fd >= 0)
                close(slave_fd);
        }

        void writePacket(const std::string &payload)
        {
            const std::string packet = std::string(rotator::ANGLESPEED_DLE) + payload + rotator::anglespeed_crc(payload) + rotator::ANGLESPEED_ETX;
            const ssize_t written = write(master_fd, packet.data(), packet.size());
            if (written != static_cast<ssize_t>(packet.size()))
                throw std::runtime_error("failed to write complete packet to pty");
        }

    private:
        static void setRaw(int fd)
        {
            termios tty = {};
            if (tcgetattr(fd, &tty) != 0)
                throw std::runtime_error("tcgetattr failed");
            cfmakeraw(&tty);
            if (tcsetattr(fd, TCSANOW, &tty) != 0)
                throw std::runtime_error("tcsetattr failed");
        }
    };

    void requireTrue(const std::string &name, bool value)
    {
        if (!value)
            throw std::runtime_error(name);
    }

    void requireNear(const std::string &name, float actual, float expected, float tolerance)
    {
        if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance)
            throw std::runtime_error(name + " expected " + std::to_string(expected) + ", got " + std::to_string(actual));
    }

    void pollHandler(rotator::AngleSpeedHandler &handler)
    {
        for (int i = 0; i < 10; i++)
        {
            handler.service();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    void testRxAndReconnectKeepNewSession()
    {
        rotator::AngleSpeedHandler handler;

        PseudoTerminal first;
        handler.set_settings({{"serialport", first.slave_name}});
        handler.connect();
        requireTrue("handler connects to first pty", handler.is_connected());

        first.writePacket("010000+01234+05678ABCD");
        pollHandler(handler);

        float az = 0;
        float el = 0;
        requireTrue("first get_pos succeeds", handler.get_pos(&az, &el) == rotator::ROT_ERROR_OK);
        requireNear("first azimuth", az, 12.34f, 1e-3f);
        requireNear("first elevation", el, 56.78f, 1e-3f);

        handler.disconnect();
        requireTrue("handler disconnects first pty", !handler.is_connected());

        PseudoTerminal second;
        handler.set_settings({{"serialport", second.slave_name}});
        handler.connect();
        requireTrue("handler connects to second pty", handler.is_connected());

        pollHandler(handler);
        requireTrue("stale callbacks do not close second pty", handler.is_connected());

        second.writePacket("020000-00125+00050DCBA");
        pollHandler(handler);

        requireTrue("second get_pos succeeds", handler.get_pos(&az, &el) == rotator::ROT_ERROR_OK);
        requireNear("second azimuth", az, -1.25f, 1e-3f);
        requireNear("second elevation", el, 0.50f, 1e-3f);

        handler.disconnect();
    }
}

int main()
{
    try
    {
        initLogger();
        logger->set_level(slog::LOG_OFF);
        testRxAndReconnectKeepNewSession();
    }
    catch (const std::exception &e)
    {
        std::cerr << "anglespeed_handler_test failed: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
