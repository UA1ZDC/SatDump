#include "anglespeed_handler.h"

#include "core/style.h"
#include "imgui/imgui.h"
#include "logger.h"

#include <cstring>
#include <functional>

namespace rotator
{
    AngleSpeedHandler::AngleSpeedHandler() : serial(io_service), read_buffer(max_buffer_size) {}

    AngleSpeedHandler::~AngleSpeedHandler()
    {
        l_disconnect();
    }

    void AngleSpeedHandler::process_serial_data(uint64_t session, const boost::system::error_code &error, size_t bytes_transferred)
    {
        std::lock_guard<std::recursive_mutex> lock(io_mutex);

        if (session != read_session || !running)
            return;

        if (error)
        {
            logger->error("Serial error: %s", error.message().c_str());
            l_disconnect();
            return;
        }

        try
        {
            std::string data(boost::asio::buffer_cast<const char *>(read_buffer.data()), bytes_transferred);
            read_buffer.consume(bytes_transferred);

            logger->trace("RX: %s", data.c_str());
            AngleSpeedRxPacket packet;
            std::string parse_error;
            if (anglespeed_parse_rx_packet(data, &packet, &parse_error))
                process_packet(packet);
            else
                logger->warn("RX packet rejected: %s", parse_error.c_str());

            if (running && session == read_session)
                start_read(session);
        }
        catch (const std::exception &e)
        {
            logger->error("Packet processing error: %s", e.what());
            if (running && session == read_session)
                start_read(session);
        }
    }

    void AngleSpeedHandler::process_packet(const AngleSpeedRxPacket &packet)
    {
        try
        {
            std::lock_guard<std::mutex> lock(data_mutex);
            process_azimuth(packet.state_ctrl, packet.azimuth);
            process_elevation(packet.state_ctrl, packet.elevation);
        }
        catch (const std::exception &e)
        {
            logger->error("Packet parsing error: %s", e.what());
        }
    }

    void AngleSpeedHandler::process_azimuth(uint16_t state_ctrl, float azimuth)
    {
        if (anglespeed_has_azimuth_sensor_fail(state_ctrl))
            logger->error("Azimuth sensor fail");
        else if (anglespeed_has_azimuth_angle_fail(state_ctrl))
            logger->error("Azimuth angle fail");
        else
            current_azimuth = azimuth;
    }

    void AngleSpeedHandler::process_elevation(uint16_t state_ctrl, float elevation)
    {
        if (anglespeed_has_elevation_sensor_fail(state_ctrl))
            logger->error("Elevation sensor fail");
        else if (anglespeed_has_elevation_angle_fail(state_ctrl))
            logger->error("Elevation angle fail");
        else
            current_elevation = elevation;
    }

    void AngleSpeedHandler::start_read(uint64_t session)
    {
        boost::asio::async_read_until(
            serial,
            read_buffer,
            ANGLESPEED_ETX,
            std::bind(&AngleSpeedHandler::process_serial_data, this, session, std::placeholders::_1, std::placeholders::_2));
    }

    void AngleSpeedHandler::l_connect(const char *address, int baudrate)
    {
        std::lock_guard<std::recursive_mutex> lock(io_mutex);

        if (is_connected())
            l_disconnect();

        try
        {
            ++read_session;
            io_service.reset();
            serial.open(address);
            serial.set_option(boost::asio::serial_port_base::baud_rate(baudrate));
            serial.set_option(boost::asio::serial_port_base::character_size(8));
            serial.set_option(boost::asio::serial_port_base::stop_bits(boost::asio::serial_port_base::stop_bits::one));
            serial.set_option(boost::asio::serial_port_base::parity(boost::asio::serial_port_base::parity::none));
            serial.set_option(boost::asio::serial_port_base::flow_control(boost::asio::serial_port_base::flow_control::none));

            running = true;
            start_read(read_session);

            logger->info("Connected to %s", address);
        }
        catch (const std::exception &e)
        {
            logger->error("Connection error: %s", e.what());
            l_disconnect();
        }
    }

    void AngleSpeedHandler::l_disconnect()
    {
        std::lock_guard<std::recursive_mutex> lock(io_mutex);

        running = false;

        try
        {
            ++read_session;
            if (serial.is_open())
            {
                serial.cancel();
                serial.close();
            }
            io_service.stop();
            io_service.reset();
        }
        catch (const std::exception &e)
        {
            logger->error("Disconnection error: %s", e.what());
        }
    }

    rotator_status_t AngleSpeedHandler::get_pos(float *az, float *el)
    {
        if (!is_connected())
            return ROT_ERROR_CON;

        std::lock_guard<std::mutex> lock(data_mutex);
        *az = current_azimuth;
        *el = current_elevation;
        return ROT_ERROR_OK;
    }

    rotator_status_t AngleSpeedHandler::set_pos(float az, float el, float az_vel, float el_vel)
    {
        std::lock_guard<std::recursive_mutex> lock(io_mutex);

        if (!is_connected())
            return ROT_ERROR_CON;

        try
        {
            std::string packet = anglespeed_make_direct_packet(seq_++, az, el, az_vel, el_vel);
            if (seq_ >= 100)
                seq_ = 0;

            boost::asio::write(serial, boost::asio::buffer(packet));
            logger->trace("TX: %s, size: %d", packet.c_str(), static_cast<int>(packet.size()));
            return ROT_ERROR_OK;
        }
        catch (const std::exception &e)
        {
            logger->error("Position set error: %s", e.what());
            l_disconnect();
            return ROT_ERROR_CON;
        }
    }

    std::string AngleSpeedHandler::get_id()
    {
        return "anglespeed";
    }

    void AngleSpeedHandler::set_settings(nlohmann::json settings)
    {
        std::string vaddress = getValueOrDefault(settings["serialport"], std::string(input_address));
        std::strncpy(input_address, vaddress.c_str(), sizeof(input_address) - 1);
        input_address[sizeof(input_address) - 1] = '\0';
    }

    nlohmann::json AngleSpeedHandler::get_settings()
    {
        nlohmann::json v;
        v["serialport"] = std::string(input_address);
        return v;
    }

    void AngleSpeedHandler::service()
    {
        std::lock_guard<std::recursive_mutex> lock(io_mutex);

        if (is_connected())
            io_service.poll();
    }

    void AngleSpeedHandler::render()
    {
        if (is_connected())
            style::beginDisabled();
        ImGui::InputText("Serial Port##serialport", input_address, sizeof(input_address));
        if (is_connected())
            style::endDisabled();

        if (is_connected())
        {
            if (ImGui::Button("Disconnect##serialdisconnect"))
                disconnect();
        }
        else
        {
            if (ImGui::Button("Connect##serialconnect"))
                connect();
        }
    }

    bool AngleSpeedHandler::is_connected()
    {
        std::lock_guard<std::recursive_mutex> lock(io_mutex);

        return serial.is_open() && running;
    }

    void AngleSpeedHandler::connect()
    {
        l_connect(input_address, baud_rate);
    }

    void AngleSpeedHandler::disconnect()
    {
        l_disconnect();
    }
}
