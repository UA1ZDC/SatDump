// CPU-only harness for test_fy.py. All coding and framing routines are
// compiled from the original SatDump snapshot. No modem or device startup.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <random>
#include <sstream>
#include <vector>

struct TestLog
{
    int errors = 0, warnings = 0;
    void trace(const char *) {}
    void warn(const char *, ...) { ++warnings; }
    void error(const char *, ...) { ++errors; }
} test_log;
auto logger = &test_log;

#include "common/codings/rotation.cpp"
#include "common/codings/randomization.cpp"
#include "common/codings/viterbi/utils.cpp"
#include "common/codings/viterbi/cc_decoder.cpp"
#include "common/codings/viterbi/cc_encoder.cpp"
#include "common/codings/viterbi/viterbi_3_4.cpp"
#include "common/codings/deframing/bpsk_ccsds_deframer.cpp"
#include "common/codings/reedsolomon/reedsolomon.cpp"
#include "diff.cpp"
#include "fy3_sync.h"

#define BUFFER_SIZE 8192
using Bytes = std::vector<uint8_t>;
using Frame = std::array<uint8_t, 1024>;
std::array<Frame, 36> truth;
Bytes stream;
uint64_t advertised_size;

namespace satdump
{
    namespace pipeline { enum { DATA_FILE, DATA_STREAM }; }
    uint64_t getFilesize(const std::string &) { return advertised_size; }
}

namespace fengyun3
{
    struct FengyunAHRPTDecoderModule
    {
        deframing::BPSK_CCSDS_Deframer deframer;
        int d_viterbi_outsync_after = 20;
        float d_viterbi_ber_threasold = 0.26f;
        bool d_invert_second_viterbi = true;
        viterbi::Viterbi3_4 viterbi1{0.26f, 20, BUFFER_SIZE, true}, viterbi2{0.26f, 20, BUFFER_SIZE, true};
        int v1, v2, vout, errors[4];
        int8_t soft_buffer[2 * BUFFER_SIZE], i_soft_buffer[BUFFER_SIZE], q_soft_buffer[BUFFER_SIZE];
        uint8_t viterbi1_out[BUFFER_SIZE], viterbi2_out[BUFFER_SIZE], diff_out[BUFFER_SIZE * 20];

        int input_data_type = satdump::pipeline::DATA_FILE;
        std::string d_input_file = "fixture.soft";
        FengyunAHRPTDecoderModule *input_fifo = this;
        size_t used = 0;
        bool eof = false, cleaned = false;
        std::vector<int> output;
        bool should_run() { return !eof; }
        void read_data(uint8_t *b, size_t n)
        {
            const size_t actual = std::min(n, stream.size() - used);
            if (actual)
                std::memcpy(b, stream.data() + used, actual);
            used += actual;
            eof = actual < n;
        }
        int read(uint8_t *b, int n)
        {
            read_data(b, n);
            return eof ? -1 : n;
        }
        void write_data(uint8_t *b, size_t n)
        {
            assert(n == 1024);
            const int id = b[4];
            output.push_back(id < int(truth.size()) && !std::memcmp(b, truth[id].data(), n) ? id : -1);
        }
        void cleanup() { cleaned = true; }
        void process();
    };
#include "process.inc"
}

Bytes encode(bool invalid_rs, bool odd = false)
{
    reedsolomon::ReedSolomon rs(reedsolomon::RS223, 0);
    std::mt19937 rng(44);
    Bytes wire;
    int x = 0, y = 0, pos = 0;
    auto send = [&](int polynomial) {
        wire.push_back(__builtin_parity(x & polynomial) ? -100 : 100);
        wire.push_back(__builtin_parity(y & polynomial) ? 100 : -100);
    };
    int carry = 0;
    for (size_t n = 0; n < truth.size(); ++n)
    {
        Frame frame{0x1a, 0xcf, 0xfc, 0x1d};
        for (int j = 4; j < 4 + 223 * 4; ++j)
            frame[j] = rng() & 255;
        frame[4] = n;
        rs.encode_interlaved(frame.data() + 4, true, 4);
        truth[n] = frame;
        if (invalid_rs)
            for (int j = 100; j < 300; ++j)
                frame[j] ^= 0xa5;
        derand_ccsds(frame.data() + 4, 1020);
        if (odd)
            for (auto &byte : frame)
            {
                const int next = byte & 1;
                byte = (carry << 7) | (byte >> 1);
                carry = next;
            }
        for (uint8_t byte : frame)
            for (int j = 6; j >= 0; j -= 2)
            {
                const int a = (byte >> (j + 1)) & 1, b = (byte >> j) & 1;
                const int exchange = (x ^ y ^ a ^ b) & 1;
                x = ((x << 1) | ((x ^ (exchange ? b : a)) & 1)) & 127;
                y = ((y << 1) | ((y ^ (exchange ? a : b)) & 1)) & 127;
                if (pos % 3 != 1) send(79);
                if (pos % 3 != 2) send(109);
                ++pos;
            }
    }
    return wire;
}

std::vector<int> decode(bool fifo = false, uint64_t advertised = 0)
{
    auto mod = std::make_unique<fengyun3::FengyunAHRPTDecoderModule>();
    test_log = {};
    advertised_size = advertised ? advertised : stream.size();
    if (fifo)
        mod->input_data_type = satdump::pipeline::DATA_STREAM;
    mod->process();
    assert(mod->cleaned && mod->used == stream.size());
    return mod->output;
}

void expect_range(const std::vector<int> &frames, int begin, int end)
{
    auto pos = frames.begin();
    for (int id = begin; id < end; ++id)
    {
        assert(std::count(frames.begin(), frames.end(), id) == 1);
        pos = std::find(pos, frames.end(), id);
        assert(pos != frames.end());
        ++pos;
    }
}

int main()
{
    const Bytes odd = encode(false, true);
    for (int shift = 0; shift < 4; ++shift)
        for (int swap = 0; swap < 2; ++swap)
        {
            stream.assign(odd.begin() + 2 * shift, odd.end());
            if (swap)
                for (size_t j = 0; j < stream.size(); j += 2)
                    std::swap(stream[j], stream[j + 1]);
            expect_range(decode(), 1, 35);
        }
    std::cout << "odd marker, four puncturing phases, both branch orders: passed" << std::endl;
    const Bytes wire = encode(false);
    constexpr int block = 2 * BUFFER_SIZE;
    for (int shift = 0; shift < 4; ++shift)
        for (int swap = 0; swap < 2; ++swap)
        {
            stream.assign(wire.begin() + 2 * shift, wire.end());
            if (swap)
                for (size_t j = 0; j < stream.size(); j += 2)
                    std::swap(stream[j], stream[j + 1]);
            auto frames = decode();
            expect_range(frames, 1, 35);
            assert(frames.size() <= truth.size());
            std::cout << "offset=" << shift << " swap=" << swap << " count=" << frames.size() << std::endl;
        }

    for (int n : {0, 1, 2, 3, 7, 4095, 4096, 10922, 10923, 10924, 10925, 16383, 16384, 16385, 16387, 32767, 32768, 32769})
    {
        stream.assign(wire.begin(), wire.begin() + n);
        const auto frames = decode();
        const int expected = (n / 2) * 3 / (4 * 4096);
        assert(int(frames.size()) == expected);
        expect_range(frames, 0, expected);
        assert(test_log.warnings == (n & 1) && test_log.errors == !n);
    }
    stream.clear();
    assert(decode(false, UINT64_MAX).empty() && test_log.errors == 1);
    stream.assign(wire.begin(), wire.begin() + block + 101);
    assert(decode(false, 2 * block).size() == 1 && test_log.errors == 1);
    assert(decode(true).size() == 1);
    std::cout << "tails, missing file, early EOF and stopped FIFO: passed" << std::endl;

    stream = encode(true);
    assert(decode().empty()); // Plausible differential symbols and ASM, invalid RS.
    stream.assign(block * 12, 0);
    assert(decode().empty());
    std::mt19937 rng(67);
    for (auto &v : stream) v = rng();
    assert(decode().empty());
    stream.insert(stream.end(), wire.begin() + 2, wire.end());
    expect_range(decode(), 1, 35);

    stream.assign(wire.begin(), wire.begin() + block * 8);
    stream.insert(stream.end(), block * 7, 0);
    stream.insert(stream.end(), wire.begin() + block * 8 + 6, wire.end());
    const auto frames = decode();
    expect_range(frames, 0, 11);
    expect_range(frames, 15, 35);
    std::cout << "bad RS, silence, noise and relock after a phase change: passed" << std::endl;
}
