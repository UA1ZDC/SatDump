#include "warp_bkd.h"
#include "logger.h"
#include "core/exception.h"
#include <map>
#include "utils/binary.h"
#include "core/resources.h"
#include "core/opencl.h"
#include <chrono>
#include <cmath>
#include <array>
#ifdef SATDUMP_MAPPI_GPU_GATE
#include "gpugate.h"
#include <cstdlib>
#endif
#include "utils/stats.h"

#include "common/geodetic/geodetic_coordinates.h"
#include "common/geodetic/vincentys_calculations.h"

namespace satdump
{
    namespace warp
    {
        double lon_shift(double lon, double shift)
        {
            if (shift == 0)
                return lon;
            lon += shift;
            if (lon > 180)
                lon -= 360;
            if (lon < -180)
                lon += 360;
            return lon;
        }

        void shift_latlon_by_lat(double *lat, double *lon, double shift)
        {
            if (shift == 0)
                return;

            double x = cos(*lat * DEG_TO_RAD) * cos(*lon * DEG_TO_RAD);
            double y = cos(*lat * DEG_TO_RAD) * sin(*lon * DEG_TO_RAD);
            double z = sin(*lat * DEG_TO_RAD);

            double theta = shift * DEG_TO_RAD;

            double x2 = x * cos(theta) + z * sin(theta);
            double y2 = y;
            double z2 = z * cos(theta) - x * sin(theta);

            *lon = atan2(y2, x2) * RAD_TO_DEG;
            double hyp = sqrt(x2 * x2 + y2 * y2);
            *lat = atan2(z2, hyp) * RAD_TO_DEG;
        }

        std::shared_ptr<projection::VizGeorefSpline2D> initTPSTransform(WarpOperation &op)
        {
            return initTPSTransform(op.ground_control_points, op.shift_lon, op.shift_lat);
        }

        std::shared_ptr<projection::VizGeorefSpline2D> initTPSTransform(std::vector<projection::GCP> gcps, int shift_lon, int shift_lat)
        {
            std::shared_ptr<projection::VizGeorefSpline2D> spline_transform = std::make_shared<projection::VizGeorefSpline2D>(2);

            // Attach (non-redundant) points to the transformation.
            std::map<std::pair<double, double>, int> oMapPixelLineToIdx;
            std::map<std::pair<double, double>, int> oMapXYToIdx;
            for (int iGCP = 0; iGCP < (int)gcps.size(); iGCP++)
            {
                double final_lon = gcps[iGCP].lon;
                double final_lat = gcps[iGCP].lat;

                // Apply the SAME composite rotation the query side applies (warpOnCPU below,
                // and both OpenCL kernels warp_image_thin_plate_spline_fp{32,64}.cl): rotate
                // about the Y axis FIRST, shift longitude SECOND. This was reversed here.
                // Rotations do not commute, so fit and query only ever agreed because the two
                // shifts were never both non-zero at once - smart_warp zeroed shift_lon
                // whenever it set shift_lat to +-90. Centring a segment on the equator needs
                // both, so the sides must be brought into agreement first. Measured on the
                // library's own fit+query composite: with both shifts set, the old order left
                // a mean residual of 1600 px (max 1851); this order leaves 0.000000 px.
                shift_latlon_by_lat(&final_lat, &final_lon, shift_lat);
                final_lon = lon_shift(final_lon, shift_lon);

                const double afPL[2] = {gcps[iGCP].x, gcps[iGCP].y};
                const double afXY[2] = {final_lon, final_lat};

                std::map<std::pair<double, double>, int>::iterator oIter(oMapPixelLineToIdx.find(std::pair<double, double>(afPL[0], afPL[1])));

                if (oIter != oMapPixelLineToIdx.end())
                {
                    if (afXY[0] == gcps[oIter->second].lon && afXY[1] == gcps[oIter->second].lat)
                        continue;
                    else
                    {
                        logger->warn("2 GCPs have the same X,Y!");
                        continue;
                    }
                }
                else
                    oMapPixelLineToIdx[std::pair<double, double>(afPL[0], afPL[1])] = iGCP;

                if (oMapXYToIdx.find(std::pair<double, double>(afXY[0], afXY[1])) != oMapXYToIdx.end())
                {
                    logger->warn("2 GCPs have the same Lat,Lon!");
                    continue;
                }
                else
                    oMapXYToIdx[std::pair<double, double>(afXY[0], afXY[1])] = iGCP;

                if (!spline_transform->add_point(afXY[0], afXY[1], afPL))
                {
                    logger->error("Error generating transformer!");
                    // return 1;
                }
            }

            logger->info("Solving TPS equations for %d GCPs...", gcps.size());
            auto solve_start = std::chrono::system_clock::now();
            bool solved = spline_transform->solve() != 0;
            if (solved)
                logger->info("Solved! Took %f", (std::chrono::system_clock::now() - solve_start).count() / 1e9);
            else
                logger->error("Failure solving!");

            return spline_transform;
        }

        WarpCropSettings choseCropArea(WarpOperation &op)
        {
            WarpCropSettings cset;
            cset.lat_min = -90;
            cset.lat_max = 90;
            cset.lon_min = -180;
            cset.lon_max = 180;
            cset.y_min = 0;
            cset.y_max = op.output_height;
            cset.x_min = 0;
            cset.x_max = op.output_width;

            std::vector<double> lat_values;
            std::vector<double> lon_values;
            for (projection::GCP &g : op.ground_control_points)
            {
                lat_values.push_back(g.lat);
                lon_values.push_back(g.lon);
            }

            double lat_min = 0;
            double lat_max = 0;
            double lon_min = 0;
            double lon_max = 0;
            lat_min = lat_max = avg_overflowless(lat_values);
            lon_min = lon_max = avg_overflowless(lon_values);

            for (projection::GCP &g : op.ground_control_points)
            {
                if (g.lat > lat_max)
                    lat_max = g.lat;
                if (g.lat < lat_min)
                    lat_min = g.lat;

                if (g.lon > lon_max)
                    lon_max = g.lon;
                if (g.lon < lon_min)
                    lon_min = g.lon;
            }

            // Round to integer degrees
            cset.lat_min = floor(lat_min);
            cset.lon_min = floor(lon_min);
            cset.lat_max = ceil(lat_max);
            cset.lon_max = ceil(lon_max);

            // Extend the crop out to the pole only when the control points actually reach
            // one. This used to be inferred from shift_lat == +-90 alone, which was safe
            // only while that value could ONLY mean "rotated for a pole". It cannot any
            // more: the per-segment equator rotation in smart_warp yields exactly +-90
            // whenever a segment centre sits near longitude +-90 - and 90 E is central
            // Siberia - which would stretch an ordinary mid-latitude canvas to the pole.
            // Measured: a segment centred at 65.9 N / 90.28 E, 2035 km from the pole, had
            // its raster grown 2.29x, 800 rows of it pure TPS extrapolation.
            //
            // Testing the GCPs directly reproduces smart_warp's own rotation criterion
            // exactly, and needs no new field in WarpOperation. That matters: the struct is
            // passed BY VALUE to performSmartWarp, so a new member landing in tail padding
            // would be read as uninitialised stack by any caller still compiled against the
            // previous header, with no linker error and no soname change. Measured on such
            // a caller: a stray 0x01 moved the crop's top edge from 78.0 to 90.0 degrees and
            // silently corrupted the product's affine georeference.
            if (op.shift_lat == 90 || op.shift_lat == -90)
            {
                const bool north = op.shift_lat == 90;
                const geodetic::geodetic_coords_t pole(north ? 90 : -90, 0, 0);
                for (projection::GCP &g : op.ground_control_points)
                {
                    if (geodetic::vincentys_inverse(geodetic::geodetic_coords_t(g.lat, g.lon, 0), pole).distance < MIN_POLE_DISTANCE)
                    {
                        if (north)
                            cset.lat_max = 90;
                        else
                            cset.lat_min = -90;
                        break;
                    }
                }
            }

            // Compute to pixels
            // Double throughout. These used float literals mixed with double operands, so
            // the compiler was free to evaluate the product in single precision - and did,
            // vectorising it as vfmadd132ps. On a knife-edge input (ceil(lat_max) = 63 with
            // output_height 16000 gives exactly 6800.0) the rounding then depends on how the
            // NEIGHBOURING code happened to vectorise, so unrelated edits could silently move
            // the raster's top edge by one row (0.0225 deg, ~2.5 km) and with it the product's
            // affine geotransform. Measured on 202607281036 SUOMI NPP VIIRS chm5: 2356x1156
            // and top latitude 63.022499 became 2356x1155 and 63.000000. The affine stayed
            // self-consistent with the raster, so it was not a georeferencing error - but it
            // was a silent size change. The knife-edge predates this patch; this removes it.
            cset.y_max = op.output_height - ((90.0 + cset.lat_min) / 180.0) * (double)op.output_height;
            cset.y_min = op.output_height - ((90.0 + cset.lat_max) / 180.0) * (double)op.output_height;
            cset.x_min = (cset.lon_min / 360.0) * (double)op.output_width + (op.output_width / 2);
            cset.x_max = (cset.lon_max / 360.0) * (double)op.output_width + (op.output_width / 2);

            // Pixels can offset it a bit - recompute to be 100% accurate
            cset.lat_max = ((op.output_height - cset.y_min) / (double)op.output_height) * 180.0 - 90.0;
            cset.lat_min = ((op.output_height - cset.y_max) / (double)op.output_height) * 180.0 - 90.0;
            cset.lon_min = (cset.x_min / (double)op.output_width) * 360.0 - 180.0;
            cset.lon_max = (cset.x_max / (double)op.output_width) * 360.0 - 180.0;

            return cset;
        }

        void ImageWarper::warpOnCPU(WarpResult &result)
        {
            // Now, warp the image
            auto cpu_start = std::chrono::system_clock::now();
            {
#pragma omp parallel for
                for (int64_t xy_ptr = 0; xy_ptr < (int64_t)result.output_image.width() * (int64_t)result.output_image.height(); xy_ptr++)
                {
                    double xx, yy;
                    double xy[2];
                    int x = (xy_ptr % result.output_image.width());
                    int y = (xy_ptr / result.output_image.width());

                    // Scale to the map
                    double lat = -((double)(y + crop_set.y_min) / (double)op.output_height) * 180 + 90;
                    double lon = ((double)(x + crop_set.x_min) / (double)op.output_width) * 360 - 180;

                    // Perform TPS
                    shift_latlon_by_lat(&lat, &lon, op.shift_lat);
                    tps->get_point(lon_shift(lon, op.shift_lon), lat, xy);
                    xx = xy[0];
                    yy = xy[1];

                    // FIX D: a degenerate/failed TPS can yield NaN/inf coordinates. (int)NaN is UB and
                    // slips past the range checks below, so get_pixel_bilinear() reads out of bounds and
                    // the OpenMP CPU warp segfaults. Reject non-finite mappings up front.
                    if (!std::isfinite(xx) || !std::isfinite(yy))
                        continue;

                    if (xx < 0 || yy < 0)
                        continue;

                    if ((int)xx > (int)op.input_image->width() - 1 || (int)yy > (int)op.input_image->height() - 1)
                        continue;

                    if (result.output_image.channels() == 4)
                    {
                        if (op.input_image->channels() == 1)
                            for (int c = 0; c < 3; c++)
                                result.output_image.set(c, y * result.output_image.width() + x, op.input_image->get_pixel_bilinear(0, xx, yy));
                        else if (op.input_image->channels() == 3 || op.input_image->channels() == 4)
                            for (int c = 0; c < 3; c++)
                                result.output_image.set(c, y * result.output_image.width() + x, op.input_image->get_pixel_bilinear(c, xx, yy));

                        if (op.input_image->channels() == 4)
                            result.output_image.set(3, y * result.output_image.width() + x, op.input_image->get_pixel_bilinear(3, xx, yy));
                        else
                            result.output_image.set(3, y * result.output_image.width() + x, 65535);
                    }
                    else
                    {
                        for (int c = 0; c < op.input_image->channels(); c++)
                            result.output_image.set(c, y * result.output_image.width() + x, op.input_image->get_pixel_bilinear(c, xx, yy));
                    }
                }
            }
            auto cpu_time = (std::chrono::system_clock::now() - cpu_start);
            logger->debug("CPU Processing Time %f", cpu_time.count() / 1e9);
        }

#ifdef USE_OPENCL
        namespace
        {
#ifdef SATDUMP_MAPPI_GPU_GATE
            // SmartWarp calls warp once for each independent TPS segment.
            // Never reserve the GPU across CPU stitching, image I/O or the next segment.
            std::optional<mappi::fastdsp::GpuGate::Lease> enterWarpSegment()
            {
                const char *path = std::getenv("MAPPI_GPU_GATE_DIR");
                if (!path || !*path)
                    return std::nullopt;
                if (*path != '/')
                    throw std::runtime_error("MAPPI_GPU_GATE_DIR must be absolute");
                using Gate = mappi::fastdsp::GpuGate;
                Gate gate(path);
                const auto begin = std::chrono::steady_clock::now();
                auto lease = gate.acquireBackground(Gate::Timeout::zero());
                if (!lease)
                {
                    logger->info("MAPPI_GPU_WAIT warp");
                    do
                        lease = gate.acquireBackground(Gate::Timeout(250));
                    while (!lease);
                }
                const auto waited = std::chrono::duration_cast<Gate::Timeout>(std::chrono::steady_clock::now() - begin);
                logger->info("MAPPI_GPU_ENTER warp wait_ms=%d", static_cast<int>(waited.count()));
                return lease;
            }
#endif
            // On a failed readback or partial allocation, unwind device resources
            // before relinquishing the segment and trying the CPU fallback.
            struct WarpResources
            {
                explicit WarpResources(cl_context ctx) : context(ctx) {}
                WarpResources(const WarpResources &) = delete;
                WarpResources &operator=(const WarpResources &) = delete;
                cl_context context;
                std::array<cl_mem, 10> buffers{};
                size_t used = 0;
                cl_command_queue queue = nullptr;
                cl_kernel kernel = nullptr;
                bool pending = false;

                static void check(cl_int status, const char *stage)
                {
                    if (status != CL_SUCCESS)
                        throw satdump_exception(std::string(stage) + " failed: " + std::to_string(status));
                }

                cl_mem allocate(size_t size)
                {
                    cl_int status = 0;
                    auto &buffer = buffers.at(used++);
                    buffer = clCreateBuffer(context, CL_MEM_READ_WRITE, size, nullptr, &status);
                    check(status, "clCreateBuffer");
                    return buffer;
                }

                ~WarpResources()
                {
                    if (pending && queue)
                        clFinish(queue);
                    if (kernel)
                        clReleaseKernel(kernel);
                    for (auto buffer : buffers)
                        if (buffer)
                            clReleaseMemObject(buffer);
                    if (queue)
                        clReleaseCommandQueue(queue);
                }
            };
        }

        void ImageWarper::warpOnGPU_fp64(WarpResult &result)
        {
            // Build GPU Kernel
            cl_program warping_program = opencl::buildCLKernel(resources::getResourcePath("opencl/warp_image_thin_plate_spline_fp64.cl"));

            cl_int err = 0;
            auto &context = satdump::opencl::ocl_context;
            auto &device = satdump::opencl::ocl_device;

            // Now, run the actual OpenCL Kernel
            auto gpu_start = std::chrono::system_clock::now();
            {
                WarpResources resources(context);
                // Images
                cl_mem buffer_map = resources.allocate(sizeof(uint16_t) * result.output_image.size());
                cl_mem buffer_img = resources.allocate(sizeof(uint16_t) * op.input_image->size());

                // TPS Stuff
                cl_mem buffer_tps_npoints = resources.allocate(sizeof(int));
                cl_mem buffer_tps_x = resources.allocate(sizeof(double) * tps->_nof_points);
                cl_mem buffer_tps_y = resources.allocate(sizeof(double) * tps->_nof_points);
                cl_mem buffer_tps_coefs1 = resources.allocate(sizeof(double) * tps->_nof_eqs);
                cl_mem buffer_tps_coefs2 = resources.allocate(sizeof(double) * tps->_nof_eqs);
                cl_mem buffer_tps_xmean = resources.allocate(sizeof(double));
                cl_mem buffer_tps_ymean = resources.allocate(sizeof(double));

                int img_settings[] = {op.output_width, op.output_height,
                                      (int)op.input_image->width(), (int)op.input_image->height(),
                                      op.input_image->channels(),
                                      result.output_image.channels(),
                                      crop_set.y_min, crop_set.y_max,
                                      crop_set.x_min, crop_set.x_max,
                                      op.shift_lon, op.shift_lat};

                cl_mem buffer_img_settings = resources.allocate(sizeof(int) * 12);

                // Create an OpenCL queue
                cl_command_queue queue = resources.queue = clCreateCommandQueue(context, device, 0, &err);
                if (err != CL_SUCCESS)
                    throw satdump_exception("Couldn't create OpenCL queue! Code " + std::to_string(err));

                // Write all of buffers to the GPU
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_map, true, 0, sizeof(uint16_t) * result.output_image.size(), result.output_image.raw_data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_img, true, 0, sizeof(uint16_t) * op.input_image->size(), op.input_image->raw_data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_npoints, true, 0, sizeof(int), &tps->_nof_points, 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_x, true, 0, sizeof(double) * tps->_nof_points, tps->x, 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_y, true, 0, sizeof(double) * tps->_nof_points, tps->y, 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_coefs1, true, 0, sizeof(double) * tps->_nof_eqs, tps->coef[0], 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_coefs2, true, 0, sizeof(double) * tps->_nof_eqs, tps->coef[1], 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_xmean, true, 0, sizeof(double), &tps->x_mean, 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_ymean, true, 0, sizeof(double), &tps->y_mean, 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_img_settings, true, 0, sizeof(int) * 12, img_settings, 0, NULL, NULL), "clEnqueueWriteBuffer");

                // Init the kernel
                cl_kernel warping_kernel = resources.kernel = clCreateKernel(warping_program, "warp_image_thin_plate_spline", &err);
                WarpResources::check(err, "clCreateKernel");
                WarpResources::check(clSetKernelArg(warping_kernel, 0, sizeof(cl_mem), &buffer_map), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 1, sizeof(cl_mem), &buffer_img), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 2, sizeof(cl_mem), &buffer_tps_npoints), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 3, sizeof(cl_mem), &buffer_tps_x), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 4, sizeof(cl_mem), &buffer_tps_y), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 5, sizeof(cl_mem), &buffer_tps_coefs1), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 6, sizeof(cl_mem), &buffer_tps_coefs2), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 7, sizeof(cl_mem), &buffer_tps_xmean), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 8, sizeof(cl_mem), &buffer_tps_ymean), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 9, sizeof(cl_mem), &buffer_img_settings), "clSetKernelArg");

                // Get proper workload size
                size_t size_wg = 0;
                size_t compute_units = 0;
                clGetDeviceInfo(device, CL_DEVICE_MAX_WORK_GROUP_SIZE, sizeof(size_t), &size_wg, NULL);
                clGetDeviceInfo(device, CL_DEVICE_MAX_COMPUTE_UNITS, sizeof(size_t), &compute_units, NULL);

                logger->debug("Workgroup size %d", size_wg * compute_units);

                // Run the kernel!
                size_t total_wg_size = int(size_wg) * int(compute_units);
                err = clEnqueueNDRangeKernel(queue, warping_kernel, 1, NULL, &total_wg_size, NULL, 0, NULL, NULL);
                if (err != CL_SUCCESS)
                    throw satdump_exception("Couldn't clEnqueueNDRangeKernel! Code " + std::to_string(err));

                resources.pending = true;
                // A blocking read waits for the segment to finish.
                WarpResources::check(clEnqueueReadBuffer(queue, buffer_map, true, 0, sizeof(uint16_t) * result.output_image.size(), result.output_image.raw_data(), 0, NULL, NULL), "clEnqueueReadBuffer");

                resources.pending = false;
            }
            auto gpu_time = (std::chrono::system_clock::now() - gpu_start);
            logger->debug("GPU Processing Time %f", gpu_time.count() / 1e9);
        }

        void ImageWarper::warpOnGPU_fp32(WarpResult &result)
        {
            // Build GPU Kernel
            cl_program warping_program = opencl::buildCLKernel(resources::getResourcePath("opencl/warp_image_thin_plate_spline_fp32.cl"));

            cl_int err = 0;
            auto &context = satdump::opencl::ocl_context;
            auto &device = satdump::opencl::ocl_device;

            // Now, run the actual OpenCL Kernel
            auto gpu_start = std::chrono::system_clock::now();
            {
                WarpResources resources(context);
                // Images
                cl_mem buffer_map = resources.allocate(sizeof(uint16_t) * result.output_image.size());
                cl_mem buffer_img = resources.allocate(sizeof(uint16_t) * op.input_image->size());

                // TPS Stuff
                cl_mem buffer_tps_npoints = resources.allocate(sizeof(float) * tps->_nof_points);
                cl_mem buffer_tps_x = resources.allocate(sizeof(float) * tps->_nof_points);
                cl_mem buffer_tps_y = resources.allocate(sizeof(float) * tps->_nof_points);
                cl_mem buffer_tps_coefs1 = resources.allocate(sizeof(float) * tps->_nof_eqs);
                cl_mem buffer_tps_coefs2 = resources.allocate(sizeof(float) * tps->_nof_eqs);
                cl_mem buffer_tps_xmean = resources.allocate(sizeof(float));
                cl_mem buffer_tps_ymean = resources.allocate(sizeof(float));

                int img_settings[] = {op.output_width, op.output_height,
                                      (int)op.input_image->width(), (int)op.input_image->height(),
                                      op.input_image->channels(),
                                      result.output_image.channels(),
                                      crop_set.y_min, crop_set.y_max,
                                      crop_set.x_min, crop_set.x_max,
                                      op.shift_lon, op.shift_lat};

                cl_mem buffer_img_settings = resources.allocate(sizeof(int) * 12);

                // Create an OpenCL queue
                cl_command_queue queue = resources.queue = clCreateCommandQueue(context, device, 0, &err);
                if (err != CL_SUCCESS)
                    throw satdump_exception("Couldn't create OpenCL queue! Code " + std::to_string(err));

                // Write all of buffers to the GPU, also converting to FP32
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_map, true, 0, sizeof(uint16_t) * result.output_image.size(), result.output_image.raw_data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_img, true, 0, sizeof(uint16_t) * op.input_image->size(), op.input_image->raw_data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_npoints, true, 0, sizeof(int), &tps->_nof_points, 0, NULL, NULL), "clEnqueueWriteBuffer");
                std::vector<float> tps_x = double_buffer_to_float(tps->x, tps->_nof_points);
                std::vector<float> tps_y = double_buffer_to_float(tps->y, tps->_nof_points);
                std::vector<float> tps_coef1 = double_buffer_to_float(tps->coef[0], tps->_nof_eqs);
                std::vector<float> tps_coef2 = double_buffer_to_float(tps->coef[1], tps->_nof_eqs);
                float tps_x_mean = tps->x_mean;
                float tps_y_mean = tps->y_mean;
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_x, true, 0, sizeof(float) * tps->_nof_points, tps_x.data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_y, true, 0, sizeof(float) * tps->_nof_points, tps_y.data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_coefs1, true, 0, sizeof(float) * tps->_nof_eqs, tps_coef1.data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_coefs2, true, 0, sizeof(float) * tps->_nof_eqs, tps_coef2.data(), 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_xmean, true, 0, sizeof(float), &tps_x_mean, 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_tps_ymean, true, 0, sizeof(float), &tps_y_mean, 0, NULL, NULL), "clEnqueueWriteBuffer");
                WarpResources::check(clEnqueueWriteBuffer(queue, buffer_img_settings, true, 0, sizeof(int) * 12, img_settings, 0, NULL, NULL), "clEnqueueWriteBuffer");

                // Init the kernel
                cl_kernel warping_kernel = resources.kernel = clCreateKernel(warping_program, "warp_image_thin_plate_spline", &err);
                WarpResources::check(err, "clCreateKernel");
                WarpResources::check(clSetKernelArg(warping_kernel, 0, sizeof(cl_mem), &buffer_map), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 1, sizeof(cl_mem), &buffer_img), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 2, sizeof(cl_mem), &buffer_tps_npoints), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 3, sizeof(cl_mem), &buffer_tps_x), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 4, sizeof(cl_mem), &buffer_tps_y), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 5, sizeof(cl_mem), &buffer_tps_coefs1), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 6, sizeof(cl_mem), &buffer_tps_coefs2), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 7, sizeof(cl_mem), &buffer_tps_xmean), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 8, sizeof(cl_mem), &buffer_tps_ymean), "clSetKernelArg");
                WarpResources::check(clSetKernelArg(warping_kernel, 9, sizeof(cl_mem), &buffer_img_settings), "clSetKernelArg");

                // Get proper workload size
                size_t size_wg = 0;
                size_t compute_units = 0;
                clGetDeviceInfo(device, CL_DEVICE_MAX_WORK_GROUP_SIZE, sizeof(size_t), &size_wg, NULL);
                clGetDeviceInfo(device, CL_DEVICE_MAX_COMPUTE_UNITS, sizeof(size_t), &compute_units, NULL);

                logger->debug("Workgroup size %d", size_wg * compute_units);

                // Run the kernel!
                size_t total_wg_size = int(size_wg) * int(compute_units);
                err = clEnqueueNDRangeKernel(queue, warping_kernel, 1, NULL, &total_wg_size, NULL, 0, NULL, NULL);
                if (err != CL_SUCCESS)
                    throw satdump_exception("Couldn't clEnqueueNDRangeKernel! Code " + std::to_string(err));

                resources.pending = true;
                // A blocking read waits for the segment to finish.
                WarpResources::check(clEnqueueReadBuffer(queue, buffer_map, true, 0, sizeof(uint16_t) * result.output_image.size(), result.output_image.raw_data(), 0, NULL, NULL), "clEnqueueReadBuffer");

                resources.pending = false;
            }
            auto gpu_time = (std::chrono::system_clock::now() - gpu_start);
            logger->debug("GPU Processing Time %f", gpu_time.count() / 1e9);
        }
#endif

        void ImageWarper::update(bool skip_tps)
        {
            if (!skip_tps)
                tps = initTPSTransform(op);
            crop_set = choseCropArea(op);
        }

        WarpResult ImageWarper::warp(bool force_double)
        {
            WarpResult result;

            // Prepare the output
            result.output_image = image::Image(16, // TODOIMG ALLOW 8-bits
                                                crop_set.x_max - crop_set.x_min, crop_set.y_max - crop_set.y_min,
                                                op.output_rgba ? 4 : op.input_image->channels());
            result.top_left = {0, 0, (double)crop_set.lon_min, (double)crop_set.lat_max};                                                                                  // 0,0
            result.top_right = {(double)result.output_image.width() - 1, 0, (double)crop_set.lon_max, (double)crop_set.lat_max};                                           // 1,0
            result.bottom_left = {0, (double)result.output_image.height() - 1, (double)crop_set.lon_min, (double)crop_set.lat_min};                                        // 0,1
            result.bottom_right = {(double)result.output_image.width() - 1, (double)result.output_image.height() - 1, (double)crop_set.lon_max, (double)crop_set.lat_min}; // 1,1

#ifdef USE_OPENCL
            if (satdump::opencl::useCL())
            {
                try
                {
#ifdef SATDUMP_MAPPI_GPU_GATE
                    auto segment = enterWarpSegment();
#endif
                    logger->debug("Using GPU! Double precision requested %d", (int)force_double);
                    satdump::opencl::setupOCLContext();
                    if (force_double)
                        warpOnGPU_fp64(result);
                    else
                        warpOnGPU_fp32(result);
#ifdef SATDUMP_MAPPI_GPU_GATE
                    if (segment)
                        logger->info("MAPPI_GPU_LEAVE warp");
#endif
                    return result;
                }
                catch (std::runtime_error &e)
                {
                    logger->error("Error warping on GPU : %s", e.what());
                }
            }
#endif

            logger->debug("Using CPU!");
            warpOnCPU(result);

            return result;
        }
    }
}