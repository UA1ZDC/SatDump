#pragma once

#include "anglespeed_protocol.h"
#include "rotator_handler.h"

#include <boost/asio.hpp>
#include <boost/asio/serial_port.hpp>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace rotator
{
    class AngleSpeedHandler : public RotatorHandler
    {
    private:
        boost::asio::io_service io_service;
        boost::asio::serial_port serial;
        std::recursive_mutex io_mutex;
        std::atomic<bool> running = false;
        uint64_t read_session = 0;
        unsigned int seq_ = 0;

        static const size_t max_buffer_size = 1024;
        boost::asio::streambuf read_buffer;
        std::mutex data_mutex;

        float current_azimuth = 0;
        float current_elevation = 0;

        int baud_rate = 115200;
        char input_address[100] = "/dev/ttyr00";

    private:
        void process_serial_data(uint64_t session, const boost::system::error_code &error, size_t bytes_transferred);
        void process_packet(const AngleSpeedRxPacket &packet);
        void process_azimuth(uint16_t state_ctrl, float azimuth);
        void process_elevation(uint16_t state_ctrl, float elevation);
        void start_read(uint64_t session);
        void l_connect(const char *address, int baudrate);
        void l_disconnect();

    public:
        AngleSpeedHandler();
        ~AngleSpeedHandler() override;

        std::string get_id() override;
        void set_settings(nlohmann::json settings) override;
        nlohmann::json get_settings() override;
        rotator_status_t get_pos(float *az, float *el) override;
        rotator_status_t set_pos(float az, float el, float az_vel = 0, float el_vel = 0) override;
        void service() override;
        void render() override;
        bool is_connected() override;
        void connect() override;
        void disconnect() override;
    };
}
