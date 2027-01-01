#include "module_fengyun_ahrpt_decoder.h"
#include "common/codings/randomization.h"
#include "common/codings/reedsolomon/reedsolomon.h"
#include "common/codings/rotation.h"
#include "common/widgets/themed_widgets.h"
#include "diff.h"
#include "fy3_sync.h"
#include "logger.h"
#include <cstdint>

#define BUFFER_SIZE 8192

namespace fengyun3
{
    FengyunAHRPTDecoderModule::FengyunAHRPTDecoderModule(std::string input_file, std::string output_file_hint, nlohmann::json parameters)
        : satdump::pipeline::base::FileStreamToFileStreamModule(input_file, output_file_hint, parameters), d_viterbi_outsync_after(parameters["viterbi_outsync_after"].get<int>()),
          d_viterbi_ber_threasold(parameters["viterbi_ber_thresold"].get<float>()), d_invert_second_viterbi(parameters["invert_second_viterbi"].get<bool>()),
          viterbi1(d_viterbi_ber_threasold, d_viterbi_outsync_after, BUFFER_SIZE, true), viterbi2(d_viterbi_ber_threasold, d_viterbi_outsync_after, BUFFER_SIZE, true)
    {
        soft_buffer = new int8_t[BUFFER_SIZE * 2];
        q_soft_buffer = new int8_t[BUFFER_SIZE];
        i_soft_buffer = new int8_t[BUFFER_SIZE];
        viterbi1_out = new uint8_t[BUFFER_SIZE];
        viterbi2_out = new uint8_t[BUFFER_SIZE];
        diff_out = new uint8_t[BUFFER_SIZE * 20];

        std::fill(errors, errors + 4, 0);
        fsfsm_file_ext = ".cadu";
    }

    FengyunAHRPTDecoderModule::~FengyunAHRPTDecoderModule()
    {
        delete[] soft_buffer;
        delete[] q_soft_buffer;
        delete[] i_soft_buffer;
        delete[] viterbi1_out;
        delete[] viterbi2_out;
        delete[] diff_out;
    }

    void FengyunAHRPTDecoderModule::process()
    {
        static_assert(BUFFER_SIZE >= TEST_BITS_LENGTH && BUFFER_SIZE % 4 == 0, "invalid FY block size");
        deframer.STATE_SYNCING = 8;
        deframer.STATE_SYNCED = 16;
        FengyunDiff diff;
        reedsolomon::ReedSolomon rs(reedsolomon::RS223);
        uint8_t frame_buffer[1024 * 10];
        uint8_t first_frame[1024];
        bool pending_frame = false, confirmed = false;

        sync::Acquisition acquisition(d_viterbi_ber_threasold, d_viterbi_outsync_after);
        sync::Phase phase;
        sync::Carry carry;
        sync::Order order = sync::Order::unknown;
        bool tracking = false;
        int prefix = 0, bad_blocks = 0, discard_bits = 0;

        const auto search_again = [&]() {
            viterbi1.reset();
            viterbi2.reset();
            tracking = confirmed = pending_frame = false;
            order = sync::Order::unknown;
            carry = {};
            diff = FengyunDiff{};
            prefix = bad_blocks = 0;
            // The core deframer has no reset API. Its first partial frame may
            // span the discontinuity. Consume it, but never let it confirm lock.
            discard_bits = deframer.CADU_SIZE - 1;
        };

        // read_data() does not expose gcount(). Bound reads to this completed
        // file, including its last block, and never replay data on a short read.
        const bool file = input_data_type == satdump::pipeline::DATA_FILE;
        uint64_t remaining = file ? satdump::getFilesize(d_input_file) : 0;
        if (file && (remaining == UINT64_MAX || remaining == 0))
        {
            logger->error("FY-3: unreadable or empty soft file: %s", d_input_file.c_str());
            cleanup();
            return;
        }
        if (file && (remaining & 1))
            logger->warn("FY-3: ignoring the final incomplete IQ pair: %s", d_input_file.c_str());
        while (should_run())
        {
            int bytes = BUFFER_SIZE * 2;
            if (file)
            {
                bytes = static_cast<int>(std::min<uint64_t>(remaining, bytes));
                if (!bytes && !carry.pending)
                    break;
                if (bytes)
                {
                    read_data(reinterpret_cast<uint8_t *>(soft_buffer), bytes);
                    if (!should_run())
                    {
                        logger->error("FY-3: short read, discarding truncated block: %s", d_input_file.c_str());
                        break;
                    }
                    remaining -= bytes;
                }
            }
            else if (input_fifo->read(reinterpret_cast<uint8_t *>(soft_buffer), bytes) != bytes)
                break;

            // A dangling byte cannot form an IQ pair.
            int pairs = bytes / 2;
            rotate_soft(soft_buffer, pairs * 2, PHASE_0, true);
            for (int i = 0; i < pairs; ++i)
            {
                i_soft_buffer[i] = soft_buffer[i * 2];
                q_soft_buffer[i] = d_invert_second_viterbi ? ~soft_buffer[i * 2 + 1] : soft_buffer[i * 2 + 1];
            }

            if (!tracking)
            {
                if (!acquisition.select(i_soft_buffer, q_soft_buffer, pairs, phase))
                    continue;
                tracking = true;
            }
            if (phase.delayed)
                pairs = carry.prepend(i_soft_buffer, q_soft_buffer, pairs, BUFFER_SIZE);

            const int valid = sync::complete_bits(pairs, phase.shift);
            if (!valid)
                continue;
            // Viterbi3_4's trellis size is fixed at construction, even when
            // work() is called with a shorter length. Supply a complete block.
            std::fill(i_soft_buffer + pairs, i_soft_buffer + BUFFER_SIZE, 0);
            std::fill(q_soft_buffer + pairs, q_soft_buffer + BUFFER_SIZE, 0);
#pragma omp parallel sections num_threads(2)
            {
#pragma omp section
                v1 = viterbi1.work(i_soft_buffer, BUFFER_SIZE, viterbi1_out);
#pragma omp section
                v2 = viterbi2.work(q_soft_buffer, BUFFER_SIZE, viterbi2_out);
            }
            vout = std::min({v1, v2, valid});
            if (!vout || viterbi1.getshift() != phase.shift || viterbi2.getshift() != phase.shift)
            {
                search_again();
                continue;
            }

            diff.work2(viterbi2_out, viterbi1_out, vout, diff_out + prefix);
            int length = prefix + 2 * vout;
            bool good = false;
            if (order == sync::Order::unknown)
                order = sync::find_order(diff_out, length);
            if (order == sync::Order::unknown)
            {
                // Preserve an ASM split across adjacent blocks.
                prefix = std::min(length, 30);
                std::memmove(diff_out, diff_out + length - prefix, prefix);
            }
            else
            {
                prefix = 0;
                if (order == sync::Order::swapped)
                    for (int i = 0; i < length; i += 2)
                        std::swap(diff_out[i], diff_out[i + 1]);

                const int skip = std::min(length, discard_bits);
                if (skip)
                {
                    deframer.work(diff_out, skip, frame_buffer);
                    discard_bits -= skip;
                }
                const int frames = deframer.work(diff_out + skip, length - skip, frame_buffer);
                for (int i = 0; i < frames; ++i)
                {
                    uint8_t *cadu = frame_buffer + 1024 * i;
                    derand_ccsds(cadu + 4, 1020);
                    rs.decode_interlaved(cadu + 4, true, 4, errors);
                    const bool correctable = std::all_of(errors, errors + 4, [](int e) { return e >= 0; });
                    good |= correctable;
                    if (!confirmed)
                    {
                        if (!correctable)
                            continue;
                        if (!pending_frame)
                        {
                            std::memcpy(first_frame, cadu, 1024);
                            pending_frame = true;
                            continue;
                        }
                        write_data(first_frame, 1024);
                        confirmed = true;
                        pending_frame = false;
                    }
                    // Keep the original output policy through brief dropouts.
                    write_data(cadu, 1024);
                }
            }

            // BER alone can stay below threshold on the wrong parity. Bound
            // time to reacquisition even if both Viterbis still claim lock.
            bad_blocks = good ? 0 : bad_blocks + 1;
            if ((!file || remaining || carry.pending) &&
                (!viterbi1.getState() || !viterbi2.getState() || bad_blocks >= 4))
                search_again();
        }
        // A short capture may contain just one complete, RS-valid CADU.
        if (pending_frame)
            write_data(first_frame, 1024);
        cleanup();
    }

    nlohmann::json FengyunAHRPTDecoderModule::getModuleStats()
    {
        auto v = satdump::pipeline::base::FileStreamToFileStreamModule::getModuleStats();
        v["deframer_lock"] = deframer.getState() == deframer.STATE_SYNCED;
        v["viterbi1_ber"] = viterbi1.ber();
        v["viterbi1_lock"] = viterbi1.getState();
        v["viterbi2_ber"] = viterbi2.ber();
        v["viterbi2_lock"] = viterbi2.getState();
        v["rs_avg"] = (errors[0] + errors[1] + errors[2] + errors[3]) / 4;
        std::string viterbi1_state = viterbi1.getState() == 0 ? "NOSYNC" : "SYNCED";
        std::string viterbi2_state = viterbi2.getState() == 0 ? "NOSYNC" : "SYNCED";
        std::string deframer_state = deframer.getState() == deframer.STATE_NOSYNC ? "NOSYNC" : (deframer.getState() == deframer.STATE_SYNCING ? "SYNCING" : "SYNCED");
        v["viterbi1_state"] = viterbi1_state;
        v["viterbi2_state"] = viterbi2_state;
        v["deframer_state"] = deframer_state;
        return v;
    }

    void FengyunAHRPTDecoderModule::drawUI(bool window)
    {
        ImGui::Begin("FengYun AHRPT Decoder", NULL, window ? 0 : NOWINDOW_FLAGS);

        float ber1 = viterbi1.ber();
        float ber2 = viterbi2.ber();

        ImGui::BeginGroup();
        {
            // Constellation
            {
                ImDrawList *draw_list = ImGui::GetWindowDrawList();
                ImVec2 rect_min = ImGui::GetCursorScreenPos();
                ImVec2 rect_max = {rect_min.x + 200 * ui_scale, rect_min.y + 200 * ui_scale};
                draw_list->AddRectFilled(rect_min, rect_max, style::theme.widget_bg);
                draw_list->PushClipRect(rect_min, rect_max);

                for (int i = 0; i < 2048; i++)
                {
                    draw_list->AddCircleFilled(ImVec2(ImGui::GetCursorScreenPos().x + (int)(100 * ui_scale + (((int8_t *)soft_buffer)[i * 2 + 0] / 127.0) * 100 * ui_scale) % int(200 * ui_scale),
                                                      ImGui::GetCursorScreenPos().y + (int)(100 * ui_scale + (((int8_t *)soft_buffer)[i * 2 + 1] / 127.0) * 100 * ui_scale) % int(200 * ui_scale)),
                                               2 * ui_scale, style::theme.constellation);
                }

                draw_list->PopClipRect();
                ImGui::Dummy(ImVec2(200 * ui_scale + 3, 200 * ui_scale + 3));
            }

            ImGui::Button("Reed-Solomon", {200, 20});
            {
                ImGui::Text("RS    : ");
                for (int i = 0; i < 4; i++)
                {
                    ImGui::SameLine();

                    if (viterbi1.getState() == 0 || viterbi2.getState() == 0 || deframer.getState() == deframer.STATE_NOSYNC)
                    {
                        ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), "%i ", i);
                    }
                    else
                    {
                        if (errors[i] == -1)
                            ImGui::TextColored(style::theme.red, "%i ", i);
                        else if (errors[i] > 0)
                            ImGui::TextColored(style::theme.orange, "%i ", i);
                        else
                            ImGui::TextColored(style::theme.green, "%i ", i);
                    }
                }
            }
        }
        ImGui::EndGroup();

        ImGui::SameLine();

        ImGui::BeginGroup();
        {

            ImGui::Button("Viterbi 1", {200 * ui_scale, 20 * ui_scale});
            {
                ImGui::Text("State : ");

                ImGui::SameLine();

                if (viterbi1.getState() == 0)
                    ImGui::TextColored(style::theme.red, "NOSYNC");
                else
                    ImGui::TextColored(style::theme.green, "SYNCED");

                ImGui::Text("BER   : ");
                ImGui::SameLine();
                ImGui::TextColored(viterbi1.getState() == 0 ? style::theme.red : style::theme.green, UITO_C_STR(ber1));

                std::memmove(&ber_history1[0], &ber_history1[1], (200 - 1) * sizeof(float));
                ber_history1[200 - 1] = ber1;

                satdump::widgets::ThemedPlotLines(style::theme.plot_bg.Value, "##1", ber_history1, IM_ARRAYSIZE(ber_history1), 0, "", 0.0f, 1.0f, ImVec2(200 * ui_scale, 50 * ui_scale));
            }

            ImGui::Button("Viterbi 2", {200 * ui_scale, 20 * ui_scale});
            {
                ImGui::Text("State : ");

                ImGui::SameLine();

                if (viterbi2.getState() == 0)
                    ImGui::TextColored(style::theme.red, "NOSYNC");
                else
                    ImGui::TextColored(style::theme.green, "SYNCED");

                ImGui::Text("BER   : ");
                ImGui::SameLine();
                ImGui::TextColored(viterbi2.getState() == 0 ? style::theme.red : style::theme.green, UITO_C_STR(ber2));

                std::memmove(&ber_history2[0], &ber_history2[1], (200 - 1) * sizeof(float));
                ber_history2[200 - 1] = ber2;

                satdump::widgets::ThemedPlotLines(style::theme.plot_bg.Value, "##2", ber_history2, IM_ARRAYSIZE(ber_history2), 0, "", 0.0f, 1.0f, ImVec2(200 * ui_scale, 50 * ui_scale));
            }

            ImGui::Spacing();

            ImGui::Button("Deframer", {200 * ui_scale, 20 * ui_scale});
            {
                ImGui::Text("State : ");

                ImGui::SameLine();

                if (viterbi1.getState() == 0 || viterbi2.getState() == 0)
                {
                    ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), "NOSYNC");
                }
                else
                {
                    if (deframer.getState() == deframer.STATE_NOSYNC)
                        ImGui::TextColored(style::theme.red, "NOSYNC");
                    else if (deframer.getState() == deframer.STATE_SYNCING)
                        ImGui::TextColored(style::theme.orange, "SYNCING");
                    else
                        ImGui::TextColored(style::theme.green, "SYNCED");
                }
            }
        }
        ImGui::EndGroup();

        drawProgressBar();

        ImGui::End();
    }

    std::string FengyunAHRPTDecoderModule::getID() { return "fengyun_ahrpt_decoder"; }

    std::shared_ptr<satdump::pipeline::ProcessingModule> FengyunAHRPTDecoderModule::getInstance(std::string input_file, std::string output_file_hint, nlohmann::json parameters)
    {
        return std::make_shared<FengyunAHRPTDecoderModule>(input_file, output_file_hint, parameters);
    }
} // namespace fengyun3
