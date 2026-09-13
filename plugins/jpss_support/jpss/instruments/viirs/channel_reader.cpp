#include "channel_reader.h"
#include "common/ccsds/ccsds_time.h"
#include "logger.h"
#include <algorithm>
#include <cmath>

namespace jpss
{
    namespace viirs
    {
        VIIRSReader::VIIRSReader(Channel &ch)
            : current_segment(ch),
              channelSettings(ch)
        {
            in_segment = false;
            currentSegment = 0;

            aec_cfg.bits_per_sample = 15;
            aec_cfg.block_size = 8;
            aec_cfg.rsi = 128;
            aec_cfg.flags = AEC_DATA_MSB | AEC_DATA_PREPROCESS;
        }

        VIIRSReader::~VIIRSReader()
        {
        }

        void VIIRSReader::feed(ccsds::CCSDSPacket &packet)
        {
            if (packet.header.apid != channelSettings.apid) // Filter out the channel we want
                return;

            if (packet.header.sequence_flag == 1) // Segment header
            {
                in_segment = true;
                segments.push_back(VIIRS_Segment(channelSettings));

                // Parse what we need
                int number_of_packets = packet.payload[8];
                get_current_seg().timestamp = ccsds::parseCCSDSTimeFull(packet, -4383);

                // Compute last segment
                endSequenceCount = packet.header.packet_sequence_count + number_of_packets + 2;
            }
            else if (in_segment && packet.header.packet_sequence_count <= endSequenceCount) // Segment body
            {
                // First, get what we need out of the header
                int detector = packet.payload[19];
                uint32_t sync_word_pattern = packet.payload[20] << 24 | packet.payload[21] << 16 | packet.payload[22] << 8 | packet.payload[23];

                // Find all detectors
                int det_offset = 88;
                for (int det_n = 0; det_n < 6; det_n++)
                {
                    if (det_offset < (int)packet.payload.size())
                    {
                        uint8_t *detector_ptr = &packet.payload[det_offset];

                        // Parse stuff
                        uint8_t fill_size = detector_ptr[0];
                        uint16_t checksum_offset = detector_ptr[2] << 8 | detector_ptr[3];
                        int data_payload_size = checksum_offset - 4;

                        // Check this detector is valid
                        if (data_payload_size <= 0)
                            continue;
                        if (checksum_offset < 4 || checksum_offset >= (packet.payload.size() - det_offset) - 4)
                            continue;

                        // Parse syncword
                        uint32_t sync_word = 0xC000FFEE;
                        if ((packet.payload.size() - det_offset) > 8)
                            sync_word = detector_ptr[checksum_offset + 4] << 24 |
                                        detector_ptr[checksum_offset + 5] << 16 |
                                        detector_ptr[checksum_offset + 6] << 8 |
                                        detector_ptr[checksum_offset + 7];

                        // Slice down payload size to actual size
                        bit_slicer_detector(data_payload_size, fill_size);

                        if (data_payload_size > 8 && (sync_word == sync_word_pattern || sync_word == 0xC000FFEE))
                        {
                            VIIRS_Segment &current_segment = get_current_seg();

                            if (detector > channelSettings.zoneHeight)
                                continue;

                            // Decompress
                            aec_cfg.next_in = (const unsigned char *)&detector_ptr[4];
                            aec_cfg.avail_in = data_payload_size - 1;
                            aec_cfg.next_out = (unsigned char *)current_segment.detector_data[detector][det_n].data();
                            aec_cfg.avail_out = current_segment.detector_data[detector][det_n].size() * 2;
                            aec_decode_init(&aec_cfg);
                            aec_decode(&aec_cfg, AEC_FLUSH);
                            aec_decode_end(&aec_cfg);

                            // We read as big-endian, now convert to little endian for this to work...
                            for (int y = 0; y < (int)current_segment.detector_data[detector][det_n].size(); y++)
                                current_segment.detector_data[detector][det_n][y] = ((current_segment.detector_data[detector][det_n][y] & 0xff) << 8) | ((current_segment.detector_data[detector][det_n][y] & 0xff00) >> 8);

                            // If this detector is oversampled, decimate and average samples
                            if (channelSettings.oversampleZone[det_n] > 1)
                            {
                                double val = 0;
                                for (int y = 0; y < channelSettings.zoneWidth[det_n] * channelSettings.oversampleZone[det_n]; y += channelSettings.oversampleZone[det_n])
                                {
                                    if (channelSettings.oversampleZone[det_n] == 2)
                                        val = (current_segment.detector_data[detector][det_n][y] + current_segment.detector_data[detector][det_n][y + 1]) / channelSettings.oversampleZone[det_n];
                                    else if (channelSettings.oversampleZone[det_n] == 3)
                                        val = (current_segment.detector_data[detector][det_n][y] + current_segment.detector_data[detector][det_n][y + 1] + current_segment.detector_data[detector][det_n][y + 2]) / channelSettings.oversampleZone[det_n];
                                    current_segment.detector_data[detector][det_n][y / channelSettings.oversampleZone[det_n]] = val;
                                }
                            }
                        }

                        det_offset += checksum_offset + 8;
                    }
                }
            }
        }

        void VIIRSReader::differentialDecode(VIIRSReader &channelSource, int decimation)
        {
            for (VIIRS_Segment &seg : segments)
            {
                bool found = false;
                for (VIIRS_Segment &seg_init : channelSource.segments)
                {
                    if (seg.timestamp == seg_init.timestamp)
                    {
                        for (int seg_line = 0; seg_line < channelSettings.zoneHeight; seg_line++)
                            for (int det_n = 0; det_n < 6; det_n++)
                                for (int y = 0; y < channelSettings.zoneWidth[det_n]; y++)
                                    seg.detector_data[seg_line][det_n][y] = (int)(seg.detector_data[seg_line][det_n][y] + seg_init.detector_data[seg_line / decimation][det_n][y / decimation]) - (int)16383;
                        found = true;
                    }
                }

                if (!found) // If we can't decode, set it to black
                    seg = VIIRS_Segment(channelSettings);
            }
        }

        image::Image VIIRSReader::getImage(double pass_t0)
        {
            timestamps.clear();

            // Place each decoded scan on a TIME-PROPORTIONAL row block.
            //
            // When scans are dropped, consecutive rows otherwise carry timestamps that
            // are several scan periods apart. The projection then has control points
            // whose ground positions jump, and the warp spline stretches the
            // neighbouring imagery across ground that was never observed - on
            // 202608070056 SUOMI NPP that painted a saturated white band (value 255)
            // straight across the 10.8um product. Inserting blank scans keeps the row
            // index proportional to time, so a gap stays a gap.
            //
            // Image::init memsets the buffer, so inserted scans are simply black; they
            // still get a synthetic timestamp below, because leaving a hole in the
            // control-point grid would put the stretch straight back.
            std::vector<size_t> dst_scan(segments.size(), 0);
            size_t nscans = segments.size();
            std::vector<double> deltas;
            double median_dt = 0;

            if (segments.size() > 2)
            {
                for (size_t i = 0; i + 1 < segments.size(); i++)
                    deltas.push_back(segments[i + 1].timestamp - segments[i].timestamp);
                std::vector<double> sorted_dt = deltas;
                std::sort(sorted_dt.begin(), sorted_dt.end());
                median_dt = sorted_dt[sorted_dt.size() / 2];
            }

            if (median_dt > 0)
            {
                // Index every scan by ABSOLUTE time from a common origin.
                //
                // The first version of this counted rows from each channel's own first
                // surviving scan (dst_scan[0] = 0 always) and sized the raster from that
                // channel's own scan count. Channels lose different scans, so their first
                // surviving scan is not the same instant - and both were then handed the
                // SAME projection config. Measured on 202608100953 SUOMI NPP: the M-band
                // rasters came out 5472/5488/5520/5552 rows tall, and composites drawn from
                // different bands sat 23.7 and 46.6 km apart on the ground, with composites
                // that mix I and M bands misregistered against themselves (CIR: 21.9 km
                // between its own red and green). Raw-raster correlation showed the row
                // offset equalling the height difference exactly (32 rows -> 31.91).
                //
                // Anchoring on a pass-wide t0 puts every channel on one time grid: a scan at
                // time t always lands on row round((t - t0) / dt), whatever else was lost.
                const long MAX_GAP_SCANS = 256;
                const double t0 = (pass_t0 >= 0) ? pass_t0 : segments[0].timestamp;
                size_t maxrow = 0;
                bool sane = true;

                for (size_t i = 0; i < segments.size(); i++)
                {
                    long k = std::lround((segments[i].timestamp - t0) / median_dt);
                    if (k < 0) // scan earlier than the declared pass start - refuse to guess
                    {
                        sane = false;
                        break;
                    }
                    dst_scan[i] = (size_t)k;
                    if ((size_t)k > maxrow)
                        maxrow = (size_t)k;
                }

                // A corrupt timestamp must not be able to size the raster arbitrarily.
                if (sane && maxrow + 1 > segments.size() * 2 + (size_t)MAX_GAP_SCANS)
                    sane = false;

                if (!sane)
                {
                    logger->warn("VIIRS: timestamps imply %zu rows against %zu decoded scans - not padding",
                                 maxrow + 1, segments.size());
                    for (size_t i = 0; i < segments.size(); i++)
                        dst_scan[i] = i;
                }
                else
                {
                    nscans = maxrow + 1;
                    if (nscans > segments.size())
                        logger->debug("VIIRS: %zu decoded scans -> %zu rows from pass start (%zu blank)",
                                      segments.size(), nscans, nscans - segments.size());
                }
            }
            else
            {
                for (size_t i = 0; i < segments.size(); i++)
                    dst_scan[i] = i;
            }

            image::Image image(16, channelSettings.totalWidth, channelSettings.zoneHeight * (nscans + 1), 1);
            timestamps.assign(nscans, -1);

            // Recompose image
            for (size_t seg_n = 0; seg_n < segments.size(); seg_n++)
            {
                VIIRS_Segment &segment = segments[seg_n];
                size_t base_line = dst_scan[seg_n] * channelSettings.zoneHeight;

                for (size_t seg_line = 0; seg_line < (size_t)channelSettings.zoneHeight; seg_line++)
                {
                    size_t current_line = base_line + ((channelSettings.zoneHeight - 1) - seg_line);
                    size_t det_offset = 0;

                    for (size_t det_n = 0; det_n < 6; det_n++)
                    {
                        // Copy & Scale bit depth
                        for (int i = 0; i < channelSettings.zoneWidth[det_n]; i++)
                            image.set(current_line * channelSettings.totalWidth + det_offset + i, segment.detector_data[seg_line][det_n][i] * channelSettings.scale);

                        // Compute next offset
                        det_offset += channelSettings.zoneWidth[det_n];
                    }
                }

                timestamps[dst_scan[seg_n]] = segment.timestamp;
            }

            // Synthetic timestamps for the inserted scans, interpolated from the last
            // real one at the median scan period.
            for (size_t i = 0; i < timestamps.size(); i++)
            {
                if (timestamps[i] >= 0)
                    continue;
                size_t prev = i;
                while (prev > 0 && timestamps[prev] < 0)
                    prev--;
                if (timestamps[prev] > 0)
                    timestamps[i] = timestamps[prev] + median_dt * (double)(i - prev);
            }

            return image;
        }
    } // namespace viirs
} // namespace jpss