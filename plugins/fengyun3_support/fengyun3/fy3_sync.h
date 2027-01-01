#pragma once

#include "common/codings/viterbi/viterbi_3_4.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>

namespace fengyun3
{
    namespace sync
    {
        // A0 B0 B1 A2 in both lanes. Viterbi3_4 tests offsets 0 and 2.
        // A neutral predecessor adds the two odd hypotheses without consuming
        // any input. The first pair on subsequent blocks is real, not padding.
        struct Phase
        {
            bool delayed = false;
            bool shift = false;
        };

        class Acquisition
        {
            static constexpr int count = TEST_BITS_LENGTH;
            static_assert(count % 4 == 0, "test must end on a puncturing period");
            const float threshold;
            std::array<std::unique_ptr<viterbi::Viterbi3_4>, 4> probes;

        public:
            Acquisition(float max_ber, int outsync_after) : threshold(max_ber)
            {
                for (auto &probe : probes)
                    probe = std::make_unique<viterbi::Viterbi3_4>(threshold, outsync_after, count, true);
            }

            bool select(const int8_t *i, const int8_t *q, int pairs, Phase &selected)
            {
                if (pairs < count)
                    return false;

                float best = threshold;
                int8_t trial[count];
                uint8_t decoded[count];
                for (int pad = 0; pad <= 1; ++pad)
                {
                    bool shift = false;
                    float score = 0;
                    for (int lane = 0; lane < 2; ++lane)
                    {
                        trial[0] = 0;
                        std::memcpy(trial + pad, lane ? q : i, count - pad);
                        auto &probe = *probes[2 * pad + lane];
                        probe.reset();
                        probe.work(trial, count, decoded);
                        if (!probe.getState() || !(probe.ber() < threshold) || (lane && probe.getshift() != shift))
                            break;

                        shift = probe.getshift();
                        score = std::max(score, probe.ber());
                        if (lane && score < best)
                        {
                            best = score;
                            selected = {pad != 0, shift};
                        }
                    }
                }
                return best < threshold;
            }
        };

        struct Carry
        {
            int8_t i = 0, q = 0;
            bool pending = false;

            // Both arrays have capacity block. Only [0, pairs) came from the
            // reader. Preserve the final pair when the leading slot is taken.
            int prepend(int8_t *first, int8_t *second, int pairs, int block)
            {
                const int moved = std::min(pairs, block - 1);
                const bool spill = pairs == block;
                const int8_t next_i = spill ? first[block - 1] : 0;
                const int8_t next_q = spill ? second[block - 1] : 0;
                std::memmove(first + 1, first, moved);
                std::memmove(second + 1, second, moved);
                first[0] = i;
                second[0] = q;
                i = next_i;
                q = next_q;
                pending = spill;
                return moved + 1;
            }
        };

        // Do not pass decisions from the erasure-filled tail into the framer.
        // Offset 0: [A0 B0] [B1] [A2]. Offset 2: [B1] [A2] [A0 B0].
        inline int complete_bits(int pairs, bool shift)
        {
            constexpr int extra[2][4] = {{0, 0, 1, 2}, {0, 1, 2, 2}};
            return pairs / 4 * 3 + extra[shift][pairs % 4];
        }

        // Swapping the inputs of FengyunDiff::work2 swaps the two output
        // bits of each symbol. Resolve this without running two trellises
        // again, or switching the stateful differential decoder midstream.
        enum class Order { unknown, normal, swapped };

        inline Order find_order(const uint8_t *bits, int size)
        {
            constexpr uint32_t marker = 0x1acffc1du;
            // A marker may start on either bit of a QPSK pair. Swap the
            // actual pairs before shifting, including both boundary pairs.
            uint32_t word = 0, swapped = 0;
            for (int j = 0; j < (size & ~1); ++j)
            {
                word = (word << 1) | bits[j];
                swapped = (swapped << 1) | bits[j ^ 1];
                if (j < 31)
                    continue;
                if (word == marker || word == ~marker)
                    return Order::normal;
                if (swapped == marker || swapped == ~marker)
                    return Order::swapped;
            }
            return Order::unknown;
        }
    } // namespace sync
} // namespace fengyun3
