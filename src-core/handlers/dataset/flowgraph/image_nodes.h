#pragma once

#include "flowgraph.h"
#include "image/expression.h"
#include "image/io.h"
#include "image/meta.h"
#include "image/processing.h"
#include "image/hue_saturation_json.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>
#include "imgui/imgui.h"
#include "projection/projection.h"
#include "projection/reprojector.h"

namespace satdump
{
    class ImageSink_Node : public NodeInternal
    {
    private:
        std::string path;

    public:
        ImageSink_Node() : NodeInternal("Image Sink") { inputs.push_back({"Image", "img"}); }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);

            image::save_img(*img, path);

            has_run = true;
        }

        void render()
        {
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputText("Path", &path);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["path"] = path;
            return j;
        }

        void from_json(nlohmann::json j) { path = j["path"]; }
    };

    class ImageSource_Node : public NodeInternal
    {
    private:
        std::string product_path;

    public:
        ImageSource_Node() : NodeInternal("Image Source") { outputs.push_back({"Image", "img"}); }

        void process()
        {
            std::shared_ptr<image::Image> img_out = std::make_shared<image::Image>();
            image::load_img(*img_out, product_path);
            outputs[0].ptr = img_out;

            has_run = true;
        }

        void render()
        {
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputText("Path", &product_path);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["path"] = product_path;
            return j;
        }

        void from_json(nlohmann::json j) { product_path = j["path"]; }
    };

    class ImageGetProj_Node : public NodeInternal
    {
    private:
        std::string path;

    public:
        ImageGetProj_Node() : NodeInternal("Image Get Projection")
        {
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Projection", "proj"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);

            std::shared_ptr<projection::Projection> ptr = std::make_shared<projection::Projection>(image::get_metadata_proj_cfg(*img));
            ptr->height = img->height();
            ptr->width = img->width();
            outputs[0].ptr = ptr;

            has_run = true;
        }

        void render() {}
        nlohmann::json to_json() { return {}; }
        void from_json(nlohmann::json j) {}
    };

    class ImageReproj_Node : public NodeInternal
    {
    private:
        std::string path;
        bool processing = false;
        float progress = 0;

    public:
        ImageReproj_Node() : NodeInternal("Reproj Image")
        {
            inputs.push_back({"Image", "img"});
            inputs.push_back({"Projection", "proj"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            processing = true;
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            std::shared_ptr<projection::Projection> proj = std::static_pointer_cast<projection::Projection>(inputs[1].ptr);

            std::shared_ptr<image::Image> img_out = std::make_shared<image::Image>();

            // TODOREWORK!!!!
            projection::ReprojectionOperation op;
            op.img = img.get();
            op.output_width = proj->width;
            op.output_height = proj->height;
            op.target_prj_info = *proj;
            //            op.target_prj_info["width"] = proj->width;
            //            op.target_prj_info["height"] = proj->height;
            auto cfg = image::get_metadata_proj_cfg(*op.img);
            cfg["width"] = img->width();
            cfg["height"] = img->height();
            image::set_metadata_proj_cfg(*op.img, cfg);
            *img_out = projection::reproject(op, &progress);

            outputs[0].ptr = img_out;

            has_run = true;
            processing = false;
        }

        void render()
        {
            if (processing)
                ImGui::ProgressBar(progress, {200 * ui_scale, 0});
        }
        nlohmann::json to_json() { return {}; }
        void from_json(nlohmann::json j) {}
    };

    class ImageExpression_Node : public NodeInternal
    {
    private:
        struct ChConfig
        {
            std::string input_name;
            std::string tokens;

            NLOHMANN_DEFINE_TYPE_INTRUSIVE(ChConfig, input_name, tokens);
        };

        std::vector<ChConfig> channels;
        std::string expression;

    public:
        ImageExpression_Node() : NodeInternal("Image Expression") { outputs.push_back({"Image", "img"}); }

        void process()
        {
            std::vector<image::ExpressionChannel> ch;
            for (int i = 0; i < channels.size(); i++)
            {
                std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[i].ptr);
                ch.push_back({channels[i].tokens, img.get()});
                logger->warn(channels[i].tokens);
            }

            std::shared_ptr<image::Image> img_out = std::make_shared<image::Image>();
            *img_out = image::generate_image_expression(ch, expression);
            outputs[0].ptr = img_out;

            has_run = true;
        }

        void render()
        {
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputTextMultiline("Expression", &expression);

            for (auto &c : channels)
            {
                ImGui::Separator();
                ImGui::Text("%s", c.input_name.c_str());
                ImGui::SameLine();
                ImGui::SetNextItemWidth(200 * ui_scale);
                ImGui::InputText(std::string("##input" + c.input_name).c_str(), &c.tokens);
            }
            ImGui::Separator();

            if (ImGui::Button("Add"))
            {
                std::string name = "Img" + std::to_string(channels.size() + 1);
                addInputDynamic({name, "img"});
                channels.push_back({name, "chimg" + std::to_string(channels.size() + 1)});
            }
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["expression"] = expression;
            j["channels"] = channels;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            expression = j["expression"];
            channels = j["channels"];
            inputs.clear();
            for (auto &c : channels)
                inputs.push_back({c.input_name, "img"});
        }
    };

    class ImageEqualize_Node : public NodeInternal
    {
    private:
        bool per_channel = false;

    public:
        ImageEqualize_Node() : NodeInternal("Equalize Image")
        {
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            image::equalize(*img, per_channel);
            outputs[0].ptr = img;

            has_run = true;
        }

        void render() { ImGui::Checkbox("Per Channel", &per_channel); }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["per_channel"] = per_channel;
            return j;
        }

        void from_json(nlohmann::json j) { per_channel = j["per_channel"]; }
    };

    class ImageSetAlpha_Node : public NodeInternal
    {
    private:
        float alpha = 1.0;

    public:
        ImageSetAlpha_Node() : NodeInternal("Set Alpha Image")
        {
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);

            if (img->channels() == 2)
            {
                for (size_t x = 0; x < img->width() * img->height(); x++)
                    img->setf(1, x, img->getf(1, x) * alpha);
            }
            else if (img->channels() == 4)
            {
                for (size_t x = 0; x < img->width() * img->height(); x++)
                    img->setf(3, x, img->getf(3, x) * alpha);
            }
            else
                logger->error("Image must have alpha!");

            outputs[0].ptr = img;

            has_run = true;
        }

        void render()
        {
            ImGui::SetNextItemWidth(200);
            ImGui::SliderFloat("Alpha", &alpha, 0, 1);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["alpha"] = alpha;
            return j;
        }

        void from_json(nlohmann::json j) { alpha = j["alpha"]; }
    };

    class ImageOverlay_Node : public NodeInternal
    {

    public:
        ImageOverlay_Node() : NodeInternal("Overlay Image")
        {
            inputs.push_back({"Image 1", "img"});
            inputs.push_back({"Image 2", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img1 = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            std::shared_ptr<image::Image> img2 = std::static_pointer_cast<image::Image>(inputs[1].ptr);

            img1->draw_image_alpha(*img2);

            outputs[0].ptr = img1;

            has_run = true;
        }

        void render() {}

        nlohmann::json to_json()
        {
            nlohmann::json j;
            return j;
        }

        void from_json(nlohmann::json j) {}
    };

    class ImageHorizontalConcat_Node : public NodeInternal
    {
    private:
        bool auto_align = false;
        bool blend_overlap = false;
        int overlap = 0;
        int right_y_offset = 0;
        int max_overlap = 64;
        int max_y_offset = 64;
        int align_skip_top = 0;
        int align_row_step = 4;
        int min_sample_value = 0;
        double min_align_score = 0.2;

        struct Alignment
        {
            int overlap = 0;
            int right_y_offset = 0;
            double score = -std::numeric_limits<double>::infinity();
            bool valid = false;
        };

        static int read_pixel(const uint8_t *data, size_t type_size, size_t index)
        {
            if (type_size == 1)
                return ((const uint8_t *)data)[index];
            return ((const uint16_t *)data)[index];
        }

        static void write_pixel(uint8_t *data, size_t type_size, size_t index, int value)
        {
            if (type_size == 1)
                ((uint8_t *)data)[index] = value;
            else
                ((uint16_t *)data)[index] = value;
        }

        Alignment find_alignment(image::Image &left, image::Image &right)
        {
            Alignment best;

            int overlap_limit = std::min<int>(max_overlap, std::min(left.width(), right.width()));
            int y_offset_limit = std::max(0, max_y_offset);
            int row_skip_top = std::max(0, align_skip_top);
            int row_step = std::max(1, align_row_step);
            int sample_floor = std::max(0, min_sample_value);

            if (overlap_limit < 1 || left.height() == 0 || right.height() == 0)
                return best;

            size_t type_size = left.typesize();
            const uint8_t *left_data = (const uint8_t *)left.raw_data();
            const uint8_t *right_data = (const uint8_t *)right.raw_data();

            for (int candidate_overlap = 1; candidate_overlap <= overlap_limit; candidate_overlap++)
            {
                std::vector<double> left_profile(left.height(), 0.0);
                std::vector<double> right_profile(right.height(), 0.0);
                double profile_normalizer = (double)candidate_overlap * (double)left.channels();

                for (int c = 0; c < left.channels(); c++)
                {
                    size_t left_channel_offset = c * left.width() * left.height();
                    size_t right_channel_offset = c * right.width() * right.height();

                    for (size_t y = 0; y < left.height(); y++)
                    {
                        for (int x = 0; x < candidate_overlap; x++)
                        {
                            size_t left_idx = left_channel_offset + y * left.width() + (left.width() - candidate_overlap + x);
                            left_profile[y] += read_pixel(left_data, type_size, left_idx);
                        }
                    }

                    for (size_t y = 0; y < right.height(); y++)
                    {
                        for (int x = 0; x < candidate_overlap; x++)
                        {
                            size_t right_idx = right_channel_offset + y * right.width() + x;
                            right_profile[y] += read_pixel(right_data, type_size, right_idx);
                        }
                    }
                }

                for (double &value : left_profile)
                    value /= profile_normalizer;
                for (double &value : right_profile)
                    value /= profile_normalizer;

                for (int candidate_y_offset = -y_offset_limit; candidate_y_offset <= y_offset_limit; candidate_y_offset++)
                {
                    int right_y_start = std::max(0, -candidate_y_offset);
                    int right_y_end = std::min<int>(right.height(), (int)left.height() - candidate_y_offset);
                    right_y_start = std::max(right_y_start, row_skip_top);
                    right_y_start = std::max(right_y_start, row_skip_top - candidate_y_offset);

                    if (right_y_end <= right_y_start)
                        continue;

                    double sum_left = 0.0;
                    double sum_right = 0.0;
                    double sum_left2 = 0.0;
                    double sum_right2 = 0.0;
                    double sum_left_right = 0.0;
                    size_t samples = 0;

                    for (int right_y = right_y_start; right_y < right_y_end; right_y += row_step)
                    {
                        int left_y = right_y + candidate_y_offset;
                        double left_value = left_profile[left_y];
                        double right_value = right_profile[right_y];

                        if (left_value <= sample_floor && right_value <= sample_floor)
                            continue;

                        sum_left += left_value;
                        sum_right += right_value;
                        sum_left2 += left_value * left_value;
                        sum_right2 += right_value * right_value;
                        sum_left_right += left_value * right_value;
                        samples++;
                    }

                    if (samples < 32)
                        continue;

                    double count = (double)samples;
                    double variance_left = sum_left2 - (sum_left * sum_left) / count;
                    double variance_right = sum_right2 - (sum_right * sum_right) / count;
                    if (variance_left <= 1e-6 || variance_right <= 1e-6)
                        continue;

                    double covariance = sum_left_right - (sum_left * sum_right) / count;
                    double score = covariance / std::sqrt(variance_left * variance_right);

                    if (score > best.score)
                    {
                        best.overlap = candidate_overlap;
                        best.right_y_offset = candidate_y_offset;
                        best.score = score;
                        best.valid = true;
                    }
                }
            }

            return best;
        }

    public:
        ImageHorizontalConcat_Node()
            : NodeInternal("Horizontal Image Concat")
        {
            inputs.push_back({"Left Image", "img"});
            inputs.push_back({"Right Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> left = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            std::shared_ptr<image::Image> right = std::static_pointer_cast<image::Image>(inputs[1].ptr);

            if (!left || !right || left->size() == 0 || right->size() == 0)
                throw satdump_exception("Horizontal Image Concat requires two valid images!");
            if (left->depth() != right->depth())
                throw satdump_exception("Horizontal Image Concat image depths must match!");
            if (left->channels() != right->channels())
                throw satdump_exception("Horizontal Image Concat channel counts must match!");

            int stitch_overlap = std::max(0, overlap);
            int stitch_y_offset = right_y_offset;

            if (auto_align)
            {
                Alignment alignment = find_alignment(*left, *right);
                if (alignment.valid && alignment.score >= min_align_score)
                {
                    stitch_overlap = alignment.overlap;
                    stitch_y_offset = alignment.right_y_offset;
                    logger->info("Horizontal Image Concat auto-align: overlap=%d right_y_offset=%d score=%.4f",
                                 stitch_overlap, stitch_y_offset, alignment.score);
                }
                else
                {
                    logger->warn("Horizontal Image Concat auto-align failed, using fallback overlap=%d right_y_offset=%d",
                                 stitch_overlap, stitch_y_offset);
                }
            }

            stitch_overlap = std::min<int>(stitch_overlap, std::min(left->width(), right->width()));

            size_t left_y_start = stitch_y_offset < 0 ? -stitch_y_offset : 0;
            size_t right_y_start = stitch_y_offset > 0 ? stitch_y_offset : 0;
            size_t right_x_start = left->width() - stitch_overlap;

            size_t out_width = left->width() + right->width() - stitch_overlap;
            size_t out_height = std::max(left_y_start + left->height(), right_y_start + right->height());
            std::shared_ptr<image::Image> out = std::make_shared<image::Image>(left->depth(), out_width, out_height, left->channels());

            size_t type_size = out->typesize();
            uint8_t *out_data = (uint8_t *)out->raw_data();
            uint8_t *left_data = (uint8_t *)left->raw_data();
            uint8_t *right_data = (uint8_t *)right->raw_data();

            for (int c = 0; c < out->channels(); c++)
            {
                size_t out_channel_offset = c * out_width * out_height;
                size_t left_channel_offset = c * left->width() * left->height();
                size_t right_channel_offset = c * right->width() * right->height();

                for (size_t y = 0; y < left->height(); y++)
                    std::memcpy(out_data + (out_channel_offset + (y + left_y_start) * out_width) * type_size,
                                left_data + (left_channel_offset + y * left->width()) * type_size,
                                left->width() * type_size);

                if (stitch_overlap > 0)
                {
                    for (size_t y = 0; y < right->height(); y++)
                    {
                        size_t out_y = y + right_y_start;
                        size_t overlap_out_idx = out_channel_offset + (out_y * out_width + right_x_start);
                        size_t right_overlap_idx = right_channel_offset + y * right->width();
                        bool left_row_present = out_y >= left_y_start && out_y < left_y_start + left->height();

                        if (!blend_overlap || !left_row_present)
                        {
                            std::memcpy(out_data + overlap_out_idx * type_size,
                                        right_data + right_overlap_idx * type_size,
                                        stitch_overlap * type_size);
                        }
                        else
                        {
                            for (int x = 0; x < stitch_overlap; x++)
                            {
                                size_t out_idx = overlap_out_idx + x;
                                size_t right_idx = right_overlap_idx + x;
                                int left_value = read_pixel(out_data, type_size, out_idx);
                                int right_value = read_pixel(right_data, type_size, right_idx);

                                if (left_value == 0)
                                    write_pixel(out_data, type_size, out_idx, right_value);
                                else if (right_value != 0)
                                {
                                    double right_weight = (double)(x + 1) / (double)(stitch_overlap + 1);
                                    int value = std::round((double)left_value * (1.0 - right_weight) + (double)right_value * right_weight);
                                    write_pixel(out_data, type_size, out_idx, out->clamp(value));
                                }
                            }
                        }
                    }
                }

                if (right->width() > (size_t)stitch_overlap)
                {
                    for (size_t y = 0; y < right->height(); y++)
                    {
                        size_t out_y = y + right_y_start;
                        std::memcpy(out_data + (out_channel_offset + out_y * out_width + right_x_start + stitch_overlap) * type_size,
                                    right_data + (right_channel_offset + y * right->width() + stitch_overlap) * type_size,
                                    (right->width() - stitch_overlap) * type_size);
                    }
                }
            }

            outputs[0].ptr = out;
            has_run = true;
        }

        void render()
        {
            ImGui::Checkbox("Auto Align", &auto_align);
            ImGui::Checkbox("Blend Overlap", &blend_overlap);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback Overlap", &overlap);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback Right Y Offset", &right_y_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Max Overlap", &max_overlap);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Max Y Offset", &max_y_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Align Skip Top", &align_skip_top);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Align Row Step", &align_row_step);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Min Sample Value", &min_sample_value);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("Min Align Score", &min_align_score);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["auto_align"] = auto_align;
            j["blend_overlap"] = blend_overlap;
            j["overlap"] = overlap;
            j["right_y_offset"] = right_y_offset;
            j["max_overlap"] = max_overlap;
            j["max_y_offset"] = max_y_offset;
            j["align_skip_top"] = align_skip_top;
            j["align_row_step"] = align_row_step;
            j["min_sample_value"] = min_sample_value;
            j["min_align_score"] = min_align_score;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            if (!j.is_object())
                return;

            auto_align = j.contains("auto_align") ? j["auto_align"].get<bool>() : auto_align;
            blend_overlap = j.contains("blend_overlap") ? j["blend_overlap"].get<bool>() : blend_overlap;
            overlap = j.contains("overlap") ? j["overlap"].get<int>() : overlap;
            right_y_offset = j.contains("right_y_offset") ? j["right_y_offset"].get<int>() : right_y_offset;
            max_overlap = j.contains("max_overlap") ? j["max_overlap"].get<int>() : max_overlap;
            max_y_offset = j.contains("max_y_offset") ? j["max_y_offset"].get<int>() : max_y_offset;
            align_skip_top = j.contains("align_skip_top") ? j["align_skip_top"].get<int>() : align_skip_top;
            align_row_step = j.contains("align_row_step") ? j["align_row_step"].get<int>() : align_row_step;
            min_sample_value = j.contains("min_sample_value") ? j["min_sample_value"].get<int>() : min_sample_value;
            min_align_score = j.contains("min_align_score") ? j["min_align_score"].get<double>() : min_align_score;
        }
    };

    class ImageAutoCenterCrop_Node : public NodeInternal
    {
    private:
        bool auto_center = true;
        bool pad_if_needed = false;
        int crop_size = 12008;
        int sample_step = 4;
        int min_sample_value = 0;
        int center_x_offset = 0;
        int center_y_offset = 0;
        int fallback_center_x = -1;
        int fallback_center_y = -1;
        double min_sample_fraction = 0.005;
        size_t min_valid_samples = 1024;

        struct Bounds
        {
            int min_x = std::numeric_limits<int>::max();
            int min_y = std::numeric_limits<int>::max();
            int max_x = std::numeric_limits<int>::min();
            int max_y = std::numeric_limits<int>::min();
            int threshold = 0;
            size_t samples = 0;
            bool valid = false;
        };

        static int read_pixel(const uint8_t *data, size_t type_size, size_t index)
        {
            if (type_size == 1)
                return ((const uint8_t *)data)[index];
            return ((const uint16_t *)data)[index];
        }

        Bounds find_bounds(image::Image &img)
        {
            Bounds bounds;

            int step = std::max(1, sample_step);
            size_t type_size = img.typesize();
            const uint8_t *data = (const uint8_t *)img.raw_data();

            int max_value = 0;
            for (int c = 0; c < img.channels(); c++)
            {
                size_t channel_offset = c * img.width() * img.height();
                for (size_t y = 0; y < img.height(); y += step)
                {
                    for (size_t x = 0; x < img.width(); x += step)
                    {
                        size_t idx = channel_offset + y * img.width() + x;
                        max_value = std::max(max_value, read_pixel(data, type_size, idx));
                    }
                }
            }

            bounds.threshold = std::max(min_sample_value, (int)std::round((double)max_value * std::max(0.0, min_sample_fraction)));

            for (size_t y = 0; y < img.height(); y += step)
            {
                for (size_t x = 0; x < img.width(); x += step)
                {
                    bool valid_pixel = false;

                    for (int c = 0; c < img.channels(); c++)
                    {
                        size_t channel_offset = c * img.width() * img.height();
                        size_t idx = channel_offset + y * img.width() + x;
                        if (read_pixel(data, type_size, idx) > bounds.threshold)
                        {
                            valid_pixel = true;
                            break;
                        }
                    }

                    if (!valid_pixel)
                        continue;

                    bounds.min_x = std::min(bounds.min_x, (int)x);
                    bounds.min_y = std::min(bounds.min_y, (int)y);
                    bounds.max_x = std::max(bounds.max_x, std::min<int>((int)img.width() - 1, (int)x + step - 1));
                    bounds.max_y = std::max(bounds.max_y, std::min<int>((int)img.height() - 1, (int)y + step - 1));
                    bounds.samples++;
                }
            }

            bounds.valid = bounds.samples >= min_valid_samples && bounds.min_x <= bounds.max_x && bounds.min_y <= bounds.max_y;
            return bounds;
        }

    public:
        ImageAutoCenterCrop_Node()
            : NodeInternal("Auto Center Crop")
        {
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);

            if (!img || img->size() == 0)
                throw satdump_exception("Auto Center Crop requires a valid image!");

            int output_size = std::max(1, crop_size);
            if (!pad_if_needed)
                output_size = std::min<int>(output_size, std::min(img->width(), img->height()));

            if (output_size < 1)
                throw satdump_exception("Auto Center Crop received an image that is too small!");

            int center_x = fallback_center_x >= 0 ? fallback_center_x : (int)img->width() / 2;
            int center_y = fallback_center_y >= 0 ? fallback_center_y : (int)img->height() / 2;

            if (auto_center)
            {
                Bounds bounds = find_bounds(*img);
                if (bounds.valid)
                {
                    center_x = (bounds.min_x + bounds.max_x) / 2;
                    center_y = (bounds.min_y + bounds.max_y) / 2;
                    logger->info("Auto Center Crop: center=%d,%d bbox=%d,%d,%d,%d threshold=%d samples=%zu",
                                 center_x, center_y, bounds.min_x, bounds.min_y, bounds.max_x, bounds.max_y, bounds.threshold, bounds.samples);
                }
                else
                {
                    logger->warn("Auto Center Crop failed, using fallback center=%d,%d", center_x, center_y);
                }
            }

            center_x += center_x_offset;
            center_y += center_y_offset;

            int crop_x0 = center_x - output_size / 2;
            int crop_y0 = center_y - output_size / 2;

            if (!pad_if_needed)
            {
                crop_x0 = std::max(0, std::min<int>(crop_x0, (int)img->width() - output_size));
                crop_y0 = std::max(0, std::min<int>(crop_y0, (int)img->height() - output_size));
            }

            std::shared_ptr<image::Image> out = std::make_shared<image::Image>(img->depth(), output_size, output_size, img->channels());

            size_t type_size = out->typesize();
            const uint8_t *src_data = (const uint8_t *)img->raw_data();
            uint8_t *dst_data = (uint8_t *)out->raw_data();

            for (int c = 0; c < img->channels(); c++)
            {
                size_t src_channel_offset = c * img->width() * img->height();
                size_t dst_channel_offset = c * out->width() * out->height();

                for (int dst_y = 0; dst_y < output_size; dst_y++)
                {
                    int src_y = crop_y0 + dst_y;
                    if (src_y < 0 || src_y >= (int)img->height())
                        continue;

                    int src_x = std::max(0, crop_x0);
                    int dst_x = std::max(0, -crop_x0);
                    int copy_width = std::min<int>(output_size - dst_x, (int)img->width() - src_x);
                    if (copy_width <= 0)
                        continue;

                    std::memcpy(dst_data + (dst_channel_offset + dst_y * out->width() + dst_x) * type_size,
                                src_data + (src_channel_offset + src_y * img->width() + src_x) * type_size,
                                copy_width * type_size);
                }
            }

            outputs[0].ptr = out;
            has_run = true;
        }

        void render()
        {
            ImGui::Checkbox("Auto Center", &auto_center);
            ImGui::Checkbox("Pad If Needed", &pad_if_needed);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Crop Size", &crop_size);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Sample Step", &sample_step);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Min Sample Value", &min_sample_value);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("Min Sample Fraction", &min_sample_fraction);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Center X Offset", &center_x_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Center Y Offset", &center_y_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback Center X", &fallback_center_x);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback Center Y", &fallback_center_y);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["auto_center"] = auto_center;
            j["pad_if_needed"] = pad_if_needed;
            j["crop_size"] = crop_size;
            j["sample_step"] = sample_step;
            j["min_sample_value"] = min_sample_value;
            j["min_sample_fraction"] = min_sample_fraction;
            j["center_x_offset"] = center_x_offset;
            j["center_y_offset"] = center_y_offset;
            j["fallback_center_x"] = fallback_center_x;
            j["fallback_center_y"] = fallback_center_y;
            j["min_valid_samples"] = min_valid_samples;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            if (!j.is_object())
                return;

            auto_center = j.contains("auto_center") ? j["auto_center"].get<bool>() : auto_center;
            pad_if_needed = j.contains("pad_if_needed") ? j["pad_if_needed"].get<bool>() : pad_if_needed;
            crop_size = j.contains("crop_size") ? j["crop_size"].get<int>() : crop_size;
            sample_step = j.contains("sample_step") ? j["sample_step"].get<int>() : sample_step;
            min_sample_value = j.contains("min_sample_value") ? j["min_sample_value"].get<int>() : min_sample_value;
            min_sample_fraction = j.contains("min_sample_fraction") ? j["min_sample_fraction"].get<double>() : min_sample_fraction;
            center_x_offset = j.contains("center_x_offset") ? j["center_x_offset"].get<int>() : center_x_offset;
            center_y_offset = j.contains("center_y_offset") ? j["center_y_offset"].get<int>() : center_y_offset;
            fallback_center_x = j.contains("fallback_center_x") ? j["fallback_center_x"].get<int>() : fallback_center_x;
            fallback_center_y = j.contains("fallback_center_y") ? j["fallback_center_y"].get<int>() : fallback_center_y;
            min_valid_samples = j.contains("min_valid_samples") ? j["min_valid_samples"].get<size_t>() : min_valid_samples;
        }
    };

    class ImageEarthDiskCrop_Node : public NodeInternal
    {
    private:
        bool auto_center = true;
        bool pad_if_needed = true;
        int crop_size = 12008;
        int sample_step = 8;
        int skip_top = 600;
        int border_sample_width = 256;
        int border_sample_height = 512;
        int threshold_offset = 400;
        double min_row_fraction = 0.05;
        double min_col_fraction = 0.05;
        int min_span = 8000;
        int fallback_center_x = -1;
        int fallback_center_y = -1;
        int max_center_shift_x = 256;
        int max_center_shift_y = 1200;
        int center_x_offset = 0;
        int center_y_offset = 0;

        struct Center
        {
            int x = 0;
            int y = 0;
            int threshold = 0;
            int row_min = -1;
            int row_max = -1;
            int col_min = -1;
            int col_max = -1;
            bool row_valid = false;
            bool col_valid = false;
        };

        static int read_pixel(const uint8_t *data, size_t type_size, size_t index)
        {
            if (type_size == 1)
                return ((const uint8_t *)data)[index];
            return ((const uint16_t *)data)[index];
        }

        int read_max_channel(image::Image &img, const uint8_t *data, size_t type_size, size_t x, size_t y)
        {
            int value = 0;
            for (int c = 0; c < img.channels(); c++)
            {
                size_t channel_offset = c * img.width() * img.height();
                value = std::max(value, read_pixel(data, type_size, channel_offset + y * img.width() + x));
            }
            return value;
        }

        int median(std::vector<int> &values)
        {
            if (values.empty())
                return 0;

            size_t mid = values.size() / 2;
            std::nth_element(values.begin(), values.begin() + mid, values.end());
            return values[mid];
        }

        Center find_center(image::Image &img)
        {
            Center center;
            center.x = fallback_center_x >= 0 ? fallback_center_x : (int)img.width() / 2;
            center.y = fallback_center_y >= 0 ? fallback_center_y : (int)img.height() / 2;

            int step = std::max(1, sample_step);
            int first_row = std::min<int>(std::max(0, skip_top), (int)img.height() - 1);
            int border_width = std::max(1, border_sample_width);
            int border_height = std::max(1, border_sample_height);
            size_t type_size = img.typesize();
            const uint8_t *data = (const uint8_t *)img.raw_data();

            std::vector<int> border_values;
            for (size_t y = first_row; y < img.height(); y += step)
            {
                bool bottom_row = y >= img.height() - std::min<int>(border_height, img.height());
                for (size_t x = 0; x < img.width(); x += step)
                {
                    bool side_col = x < (size_t)border_width || x >= img.width() - std::min<int>(border_width, img.width());
                    if (!bottom_row && !side_col)
                        continue;
                    border_values.push_back(read_max_channel(img, data, type_size, x, y));
                }
            }

            center.threshold = median(border_values) + std::max(0, threshold_offset);

            int best_row_min = -1;
            int best_row_max = -1;
            int current_row_min = -1;
            int best_row_len = 0;
            int sampled_cols = 0;
            for (size_t x = 0; x < img.width(); x += step)
                sampled_cols++;

            for (size_t y = first_row; y < img.height(); y += step)
            {
                int valid_cols = 0;
                for (size_t x = 0; x < img.width(); x += step)
                {
                    if (read_max_channel(img, data, type_size, x, y) > center.threshold)
                        valid_cols++;
                }

                bool inside = sampled_cols > 0 && ((double)valid_cols / (double)sampled_cols) >= min_row_fraction;
                if (inside && current_row_min < 0)
                    current_row_min = y;

                if ((!inside || y + step >= img.height()) && current_row_min >= 0)
                {
                    int row_max = inside ? std::min<int>((int)img.height() - 1, (int)y + step - 1) : (int)y - step;
                    int row_len = row_max - current_row_min + 1;
                    if (row_len > best_row_len)
                    {
                        best_row_len = row_len;
                        best_row_min = current_row_min;
                        best_row_max = row_max;
                    }
                    current_row_min = -1;
                }
            }

            if (best_row_len >= min_span)
            {
                center.row_valid = true;
                center.row_min = best_row_min;
                center.row_max = best_row_max;
                center.y = (best_row_min + best_row_max) / 2;
            }

            int best_col_min = -1;
            int best_col_max = -1;
            int current_col_min = -1;
            int best_col_len = 0;
            int sampled_rows = 0;
            for (size_t y = first_row; y < img.height(); y += step)
                sampled_rows++;

            for (size_t x = 0; x < img.width(); x += step)
            {
                int valid_rows = 0;
                for (size_t y = first_row; y < img.height(); y += step)
                {
                    if (read_max_channel(img, data, type_size, x, y) > center.threshold)
                        valid_rows++;
                }

                bool inside = sampled_rows > 0 && ((double)valid_rows / (double)sampled_rows) >= min_col_fraction;
                if (inside && current_col_min < 0)
                    current_col_min = x;

                if ((!inside || x + step >= img.width()) && current_col_min >= 0)
                {
                    int col_max = inside ? std::min<int>((int)img.width() - 1, (int)x + step - 1) : (int)x - step;
                    int col_len = col_max - current_col_min + 1;
                    if (col_len > best_col_len)
                    {
                        best_col_len = col_len;
                        best_col_min = current_col_min;
                        best_col_max = col_max;
                    }
                    current_col_min = -1;
                }
            }

            if (best_col_len >= std::min<int>(min_span, img.width() / 2))
            {
                center.col_valid = true;
                center.col_min = best_col_min;
                center.col_max = best_col_max;
                center.x = (best_col_min + best_col_max) / 2;
            }

            if (fallback_center_x >= 0)
                center.x = std::max(fallback_center_x - std::max(0, max_center_shift_x),
                                    std::min(center.x, fallback_center_x + std::max(0, max_center_shift_x)));
            if (fallback_center_y >= 0)
                center.y = std::max(fallback_center_y - std::max(0, max_center_shift_y),
                                    std::min(center.y, fallback_center_y + std::max(0, max_center_shift_y)));

            center.x += center_x_offset;
            center.y += center_y_offset;
            return center;
        }

    public:
        ImageEarthDiskCrop_Node()
            : NodeInternal("Earth Disk Crop")
        {
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            if (!img || img->size() == 0)
                throw satdump_exception("Earth Disk Crop requires a valid image!");

            int output_size = std::max(1, crop_size);
            if (!pad_if_needed)
                output_size = std::min<int>(output_size, std::min(img->width(), img->height()));

            Center center;
            center.x = fallback_center_x >= 0 ? fallback_center_x : (int)img->width() / 2;
            center.y = fallback_center_y >= 0 ? fallback_center_y : (int)img->height() / 2;
            if (auto_center)
                center = find_center(*img);

            logger->info("Earth Disk Crop: center=%d,%d row_span=%d,%d col_span=%d,%d threshold=%d row_valid=%d col_valid=%d",
                         center.x, center.y, center.row_min, center.row_max, center.col_min, center.col_max,
                         center.threshold, center.row_valid ? 1 : 0, center.col_valid ? 1 : 0);

            int crop_x0 = center.x - output_size / 2;
            int crop_y0 = center.y - output_size / 2;

            if (!pad_if_needed)
            {
                crop_x0 = std::max(0, std::min<int>(crop_x0, (int)img->width() - output_size));
                crop_y0 = std::max(0, std::min<int>(crop_y0, (int)img->height() - output_size));
            }

            std::shared_ptr<image::Image> out = std::make_shared<image::Image>(img->depth(), output_size, output_size, img->channels());

            size_t type_size = out->typesize();
            const uint8_t *src_data = (const uint8_t *)img->raw_data();
            uint8_t *dst_data = (uint8_t *)out->raw_data();

            for (int c = 0; c < img->channels(); c++)
            {
                size_t src_channel_offset = c * img->width() * img->height();
                size_t dst_channel_offset = c * out->width() * out->height();

                for (int dst_y = 0; dst_y < output_size; dst_y++)
                {
                    int src_y = crop_y0 + dst_y;
                    if (src_y < 0 || src_y >= (int)img->height())
                        continue;

                    int src_x = std::max(0, crop_x0);
                    int dst_x = std::max(0, -crop_x0);
                    int copy_width = std::min<int>(output_size - dst_x, (int)img->width() - src_x);
                    if (copy_width <= 0)
                        continue;

                    std::memcpy(dst_data + (dst_channel_offset + dst_y * out->width() + dst_x) * type_size,
                                src_data + (src_channel_offset + src_y * img->width() + src_x) * type_size,
                                copy_width * type_size);
                }
            }

            outputs[0].ptr = out;
            has_run = true;
        }

        void render()
        {
            ImGui::Checkbox("Auto Center", &auto_center);
            ImGui::Checkbox("Pad If Needed", &pad_if_needed);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Crop Size", &crop_size);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Sample Step", &sample_step);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Skip Top", &skip_top);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Threshold Offset", &threshold_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("Min Row Fraction", &min_row_fraction);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("Min Col Fraction", &min_col_fraction);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback Center X", &fallback_center_x);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback Center Y", &fallback_center_y);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["auto_center"] = auto_center;
            j["pad_if_needed"] = pad_if_needed;
            j["crop_size"] = crop_size;
            j["sample_step"] = sample_step;
            j["skip_top"] = skip_top;
            j["border_sample_width"] = border_sample_width;
            j["border_sample_height"] = border_sample_height;
            j["threshold_offset"] = threshold_offset;
            j["min_row_fraction"] = min_row_fraction;
            j["min_col_fraction"] = min_col_fraction;
            j["min_span"] = min_span;
            j["fallback_center_x"] = fallback_center_x;
            j["fallback_center_y"] = fallback_center_y;
            j["max_center_shift_x"] = max_center_shift_x;
            j["max_center_shift_y"] = max_center_shift_y;
            j["center_x_offset"] = center_x_offset;
            j["center_y_offset"] = center_y_offset;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            if (!j.is_object())
                return;

            auto_center = j.contains("auto_center") ? j["auto_center"].get<bool>() : auto_center;
            pad_if_needed = j.contains("pad_if_needed") ? j["pad_if_needed"].get<bool>() : pad_if_needed;
            crop_size = j.contains("crop_size") ? j["crop_size"].get<int>() : crop_size;
            sample_step = j.contains("sample_step") ? j["sample_step"].get<int>() : sample_step;
            skip_top = j.contains("skip_top") ? j["skip_top"].get<int>() : skip_top;
            border_sample_width = j.contains("border_sample_width") ? j["border_sample_width"].get<int>() : border_sample_width;
            border_sample_height = j.contains("border_sample_height") ? j["border_sample_height"].get<int>() : border_sample_height;
            threshold_offset = j.contains("threshold_offset") ? j["threshold_offset"].get<int>() : threshold_offset;
            min_row_fraction = j.contains("min_row_fraction") ? j["min_row_fraction"].get<double>() : min_row_fraction;
            min_col_fraction = j.contains("min_col_fraction") ? j["min_col_fraction"].get<double>() : min_col_fraction;
            min_span = j.contains("min_span") ? j["min_span"].get<int>() : min_span;
            fallback_center_x = j.contains("fallback_center_x") ? j["fallback_center_x"].get<int>() : fallback_center_x;
            fallback_center_y = j.contains("fallback_center_y") ? j["fallback_center_y"].get<int>() : fallback_center_y;
            max_center_shift_x = j.contains("max_center_shift_x") ? j["max_center_shift_x"].get<int>() : max_center_shift_x;
            max_center_shift_y = j.contains("max_center_shift_y") ? j["max_center_shift_y"].get<int>() : max_center_shift_y;
            center_x_offset = j.contains("center_x_offset") ? j["center_x_offset"].get<int>() : center_x_offset;
            center_y_offset = j.contains("center_y_offset") ? j["center_y_offset"].get<int>() : center_y_offset;
        }
    };

    class ImageCommonNormalize_Node : public NodeInternal
    {
    private:
        bool auto_levels = true;
        int sample_step = 8;
        double black_percentile = 1.0;
        double white_percentile = 99.7;
        int black_level = 0;
        int white_level = 65535;
        double gain = 1.0;

        static int read_pixel(const uint8_t *data, size_t type_size, size_t index)
        {
            if (type_size == 1)
                return ((const uint8_t *)data)[index];
            return ((const uint16_t *)data)[index];
        }

        static void write_pixel(uint8_t *data, size_t type_size, size_t index, int value)
        {
            if (type_size == 1)
                ((uint8_t *)data)[index] = value;
            else
                ((uint16_t *)data)[index] = value;
        }

        int percentile(std::vector<int> values, double percent)
        {
            if (values.empty())
                return 0;

            double clamped_percent = std::max(0.0, std::min(100.0, percent));
            size_t index = std::min(values.size() - 1, (size_t)std::round((clamped_percent / 100.0) * (double)(values.size() - 1)));
            std::nth_element(values.begin(), values.begin() + index, values.end());
            return values[index];
        }

    public:
        ImageCommonNormalize_Node()
            : NodeInternal("Common Normalize")
        {
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            if (!img || img->size() == 0)
                throw satdump_exception("Common Normalize requires a valid image!");

            int step = std::max(1, sample_step);
            size_t type_size = img->typesize();
            const uint8_t *src_data = (const uint8_t *)img->raw_data();

            int black = black_level;
            int white = white_level;

            if (auto_levels)
            {
                std::vector<int> samples;
                samples.reserve((img->width() / step + 1) * (img->height() / step + 1) * img->channels());
                for (int c = 0; c < img->channels(); c++)
                {
                    size_t channel_offset = c * img->width() * img->height();
                    for (size_t y = 0; y < img->height(); y += step)
                    {
                        for (size_t x = 0; x < img->width(); x += step)
                        {
                            samples.push_back(read_pixel(src_data, type_size, channel_offset + y * img->width() + x));
                        }
                    }
                }

                black = percentile(samples, black_percentile);
                white = percentile(samples, white_percentile);
            }

            if (white <= black)
                white = black + 1;

            std::shared_ptr<image::Image> out = std::make_shared<image::Image>(img->depth(), img->width(), img->height(), img->channels());
            uint8_t *dst_data = (uint8_t *)out->raw_data();
            double scale = gain * (double)out->maxval() / (double)(white - black);

            for (int c = 0; c < img->channels(); c++)
            {
                size_t channel_offset = c * img->width() * img->height();
                for (size_t y = 0; y < img->height(); y++)
                {
                    for (size_t x = 0; x < img->width(); x++)
                    {
                        size_t idx = channel_offset + y * img->width() + x;
                        int value = (int)std::round((double)(read_pixel(src_data, type_size, idx) - black) * scale);
                        write_pixel(dst_data, type_size, idx, out->clamp(value));
                    }
                }
            }

            logger->info("Common Normalize: black=%d white=%d gain=%.3f", black, white, gain);

            outputs[0].ptr = out;
            has_run = true;
        }

        void render()
        {
            ImGui::Checkbox("Auto Levels", &auto_levels);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Sample Step", &sample_step);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("Black Percentile", &black_percentile);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("White Percentile", &white_percentile);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Black Level", &black_level);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("White Level", &white_level);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("Gain", &gain);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["auto_levels"] = auto_levels;
            j["sample_step"] = sample_step;
            j["black_percentile"] = black_percentile;
            j["white_percentile"] = white_percentile;
            j["black_level"] = black_level;
            j["white_level"] = white_level;
            j["gain"] = gain;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            if (!j.is_object())
                return;

            auto_levels = j.contains("auto_levels") ? j["auto_levels"].get<bool>() : auto_levels;
            sample_step = j.contains("sample_step") ? j["sample_step"].get<int>() : sample_step;
            black_percentile = j.contains("black_percentile") ? j["black_percentile"].get<double>() : black_percentile;
            white_percentile = j.contains("white_percentile") ? j["white_percentile"].get<double>() : white_percentile;
            black_level = j.contains("black_level") ? j["black_level"].get<int>() : black_level;
            white_level = j.contains("white_level") ? j["white_level"].get<int>() : white_level;
            gain = j.contains("gain") ? j["gain"].get<double>() : gain;
        }
    };

    class ImageAlignToReference_Node : public NodeInternal
    {
    private:
        bool auto_align = true;
        int fallback_x_offset = 0;
        int fallback_y_offset = 0;
        int max_x_offset = 64;
        int max_y_offset = 64;
        int coarse_step = 4;
        int coarse_sample_step = 16;
        int fine_radius = 6;
        int fine_sample_step = 4;
        int roi_width = 4096;
        int roi_height = 4096;
        int min_sample_value = 0;
        size_t min_samples = 2048;
        double min_align_score = 0.05;
        bool use_gradient = true;
        bool prealign_centers = true;
        int reference_center_x = -1;
        int reference_center_y = -1;
        int target_center_x = -1;
        int target_center_y = -1;

        struct Alignment
        {
            int x_offset = 0;
            int y_offset = 0;
            double score = -std::numeric_limits<double>::infinity();
            size_t samples = 0;
            bool valid = false;
        };

        static int read_pixel(const uint8_t *data, size_t type_size, size_t index)
        {
            if (type_size == 1)
                return ((const uint8_t *)data)[index];
            return ((const uint16_t *)data)[index];
        }

        double read_luma(image::Image &img, const uint8_t *data, size_t type_size, int x, int y)
        {
            double value = 0.0;
            for (int c = 0; c < img.channels(); c++)
            {
                size_t channel_offset = c * img.width() * img.height();
                value += read_pixel(data, type_size, channel_offset + y * img.width() + x);
            }
            return value / (double)img.channels();
        }

        double read_feature(image::Image &img, const uint8_t *data, size_t type_size, int x, int y)
        {
            if (!use_gradient)
                return read_luma(img, data, type_size, x, y);

            int width = (int)img.width();
            int height = (int)img.height();
            int x0 = std::max(0, x - 1);
            int x1 = std::min(width - 1, x + 1);
            int y0 = std::max(0, y - 1);
            int y1 = std::min(height - 1, y + 1);

            double dx = read_luma(img, data, type_size, x1, y) - read_luma(img, data, type_size, x0, y);
            double dy = read_luma(img, data, type_size, x, y1) - read_luma(img, data, type_size, x, y0);
            return std::abs(dx) + std::abs(dy);
        }

        Alignment score_offset(image::Image &reference, image::Image &target, int x_offset, int y_offset, int sample_step)
        {
            Alignment result;
            result.x_offset = x_offset;
            result.y_offset = y_offset;

            int ref_width = (int)reference.width();
            int ref_height = (int)reference.height();
            int tgt_width = (int)target.width();
            int tgt_height = (int)target.height();

            int width = roi_width > 0 ? std::min(roi_width, ref_width) : ref_width;
            int height = roi_height > 0 ? std::min(roi_height, ref_height) : ref_height;
            int x0 = std::max(0, (ref_width - width) / 2);
            int y0 = std::max(0, (ref_height - height) / 2);
            int x1 = std::min(ref_width, x0 + width);
            int y1 = std::min(ref_height, y0 + height);
            int step = std::max(1, sample_step);
            int sample_floor = std::max(0, min_sample_value);

            size_t ref_type_size = reference.typesize();
            size_t tgt_type_size = target.typesize();
            const uint8_t *ref_data = (const uint8_t *)reference.raw_data();
            const uint8_t *tgt_data = (const uint8_t *)target.raw_data();

            double sum_ref = 0.0;
            double sum_tgt = 0.0;
            double sum_ref2 = 0.0;
            double sum_tgt2 = 0.0;
            double sum_ref_tgt = 0.0;

            for (int y = y0; y < y1; y += step)
            {
                int target_y = y - y_offset;
                if (target_y < 0 || target_y >= tgt_height)
                    continue;

                for (int x = x0; x < x1; x += step)
                {
                    int target_x = x - x_offset;
                    if (target_x < 0 || target_x >= tgt_width)
                        continue;

                    double ref_value = read_feature(reference, ref_data, ref_type_size, x, y);
                    double tgt_value = read_feature(target, tgt_data, tgt_type_size, target_x, target_y);
                    if (ref_value <= sample_floor && tgt_value <= sample_floor)
                        continue;

                    sum_ref += ref_value;
                    sum_tgt += tgt_value;
                    sum_ref2 += ref_value * ref_value;
                    sum_tgt2 += tgt_value * tgt_value;
                    sum_ref_tgt += ref_value * tgt_value;
                    result.samples++;
                }
            }

            if (result.samples < min_samples)
                return result;

            double count = (double)result.samples;
            double variance_ref = sum_ref2 - (sum_ref * sum_ref) / count;
            double variance_tgt = sum_tgt2 - (sum_tgt * sum_tgt) / count;
            if (variance_ref <= 1e-6 || variance_tgt <= 1e-6)
                return result;

            double covariance = sum_ref_tgt - (sum_ref * sum_tgt) / count;
            result.score = covariance / std::sqrt(variance_ref * variance_tgt);
            result.valid = std::isfinite(result.score);
            return result;
        }

        Alignment find_alignment(image::Image &reference, image::Image &target)
        {
            Alignment best;

            int fallback_x = fallback_x_offset;
            int fallback_y = fallback_y_offset;
            if (prealign_centers && reference_center_x >= 0 && reference_center_y >= 0 && target_center_x >= 0 && target_center_y >= 0)
            {
                fallback_x += reference_center_x - target_center_x;
                fallback_y += reference_center_y - target_center_y;
            }
            int x_radius = std::max(0, max_x_offset);
            int y_radius = std::max(0, max_y_offset);
            int candidate_step = std::max(1, coarse_step);

            for (int y = fallback_y - y_radius; y <= fallback_y + y_radius; y += candidate_step)
            {
                for (int x = fallback_x - x_radius; x <= fallback_x + x_radius; x += candidate_step)
                {
                    Alignment candidate = score_offset(reference, target, x, y, coarse_sample_step);
                    if (candidate.valid && candidate.score > best.score)
                        best = candidate;
                }
            }

            if (!best.valid)
                return best;

            Alignment fine_best = best;
            int fine = std::max(0, fine_radius);
            for (int y = std::max(fallback_y - y_radius, best.y_offset - fine);
                 y <= std::min(fallback_y + y_radius, best.y_offset + fine); y++)
            {
                for (int x = std::max(fallback_x - x_radius, best.x_offset - fine);
                     x <= std::min(fallback_x + x_radius, best.x_offset + fine); x++)
                {
                    Alignment candidate = score_offset(reference, target, x, y, fine_sample_step);
                    if (candidate.valid && candidate.score > fine_best.score)
                        fine_best = candidate;
                }
            }

            return fine_best;
        }

        std::shared_ptr<image::Image> shifted_to_reference_canvas(image::Image &reference, image::Image &target, int x_offset, int y_offset)
        {
            std::shared_ptr<image::Image> out = std::make_shared<image::Image>(target.depth(), reference.width(), reference.height(), target.channels());

            size_t type_size = out->typesize();
            const uint8_t *src_data = (const uint8_t *)target.raw_data();
            uint8_t *dst_data = (uint8_t *)out->raw_data();
            int out_width = (int)out->width();
            int out_height = (int)out->height();
            int target_width = (int)target.width();
            int target_height = (int)target.height();

            int src_x_start = x_offset < 0 ? -x_offset : 0;
            int dst_x_start = x_offset > 0 ? x_offset : 0;
            int copy_width = std::min(target_width - src_x_start, out_width - dst_x_start);
            if (copy_width <= 0)
                return out;

            for (int c = 0; c < target.channels(); c++)
            {
                size_t src_channel_offset = c * target.width() * target.height();
                size_t dst_channel_offset = c * out->width() * out->height();

                for (int src_y = 0; src_y < target_height; src_y++)
                {
                    int dst_y = src_y + y_offset;
                    if (dst_y < 0 || dst_y >= out_height)
                        continue;

                    std::memcpy(dst_data + (dst_channel_offset + dst_y * out->width() + dst_x_start) * type_size,
                                src_data + (src_channel_offset + src_y * target.width() + src_x_start) * type_size,
                                copy_width * type_size);
                }
            }

            return out;
        }

    public:
        ImageAlignToReference_Node()
            : NodeInternal("Align To Reference")
        {
            inputs.push_back({"Reference Image", "img"});
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> reference = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            std::shared_ptr<image::Image> target = std::static_pointer_cast<image::Image>(inputs[1].ptr);

            if (!reference || !target || reference->size() == 0 || target->size() == 0)
                throw satdump_exception("Align To Reference requires two valid images!");
            if (reference->depth() != target->depth())
                throw satdump_exception("Align To Reference image depths must match!");

            int x_offset = fallback_x_offset;
            int y_offset = fallback_y_offset;

            if (auto_align)
            {
                Alignment alignment = find_alignment(*reference, *target);
                if (alignment.valid && alignment.score >= min_align_score)
                {
                    x_offset = alignment.x_offset;
                    y_offset = alignment.y_offset;
                    logger->info("Align To Reference auto-align: x_offset=%d y_offset=%d score=%.4f samples=%zu",
                                 x_offset, y_offset, alignment.score, alignment.samples);
                }
                else
                {
                    logger->warn("Align To Reference auto-align failed, using fallback x_offset=%d y_offset=%d",
                                 x_offset, y_offset);
                }
            }

            outputs[0].ptr = shifted_to_reference_canvas(*reference, *target, x_offset, y_offset);
            has_run = true;
        }

        void render()
        {
            ImGui::Checkbox("Auto Align", &auto_align);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback X Offset", &fallback_x_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Fallback Y Offset", &fallback_y_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Max X Offset", &max_x_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("Max Y Offset", &max_y_offset);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("ROI Width", &roi_width);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputInt("ROI Height", &roi_height);
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputDouble("Min Align Score", &min_align_score);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["auto_align"] = auto_align;
            j["fallback_x_offset"] = fallback_x_offset;
            j["fallback_y_offset"] = fallback_y_offset;
            j["max_x_offset"] = max_x_offset;
            j["max_y_offset"] = max_y_offset;
            j["coarse_step"] = coarse_step;
            j["coarse_sample_step"] = coarse_sample_step;
            j["fine_radius"] = fine_radius;
            j["fine_sample_step"] = fine_sample_step;
            j["roi_width"] = roi_width;
            j["roi_height"] = roi_height;
            j["min_sample_value"] = min_sample_value;
            j["min_samples"] = min_samples;
            j["min_align_score"] = min_align_score;
            j["use_gradient"] = use_gradient;
            j["prealign_centers"] = prealign_centers;
            j["reference_center_x"] = reference_center_x;
            j["reference_center_y"] = reference_center_y;
            j["target_center_x"] = target_center_x;
            j["target_center_y"] = target_center_y;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            if (!j.is_object())
                return;

            auto_align = j.contains("auto_align") ? j["auto_align"].get<bool>() : auto_align;
            fallback_x_offset = j.contains("fallback_x_offset") ? j["fallback_x_offset"].get<int>() : fallback_x_offset;
            fallback_y_offset = j.contains("fallback_y_offset") ? j["fallback_y_offset"].get<int>() : fallback_y_offset;
            max_x_offset = j.contains("max_x_offset") ? j["max_x_offset"].get<int>() : max_x_offset;
            max_y_offset = j.contains("max_y_offset") ? j["max_y_offset"].get<int>() : max_y_offset;
            coarse_step = j.contains("coarse_step") ? j["coarse_step"].get<int>() : coarse_step;
            coarse_sample_step = j.contains("coarse_sample_step") ? j["coarse_sample_step"].get<int>() : coarse_sample_step;
            fine_radius = j.contains("fine_radius") ? j["fine_radius"].get<int>() : fine_radius;
            fine_sample_step = j.contains("fine_sample_step") ? j["fine_sample_step"].get<int>() : fine_sample_step;
            roi_width = j.contains("roi_width") ? j["roi_width"].get<int>() : roi_width;
            roi_height = j.contains("roi_height") ? j["roi_height"].get<int>() : roi_height;
            min_sample_value = j.contains("min_sample_value") ? j["min_sample_value"].get<int>() : min_sample_value;
            min_samples = j.contains("min_samples") ? j["min_samples"].get<size_t>() : min_samples;
            min_align_score = j.contains("min_align_score") ? j["min_align_score"].get<double>() : min_align_score;
            use_gradient = j.contains("use_gradient") ? j["use_gradient"].get<bool>() : use_gradient;
            prealign_centers = j.contains("prealign_centers") ? j["prealign_centers"].get<bool>() : prealign_centers;
            reference_center_x = j.contains("reference_center_x") ? j["reference_center_x"].get<int>() : reference_center_x;
            reference_center_y = j.contains("reference_center_y") ? j["reference_center_y"].get<int>() : reference_center_y;
            target_center_x = j.contains("target_center_x") ? j["target_center_x"].get<int>() : target_center_x;
            target_center_y = j.contains("target_center_y") ? j["target_center_y"].get<int>() : target_center_y;
        }
    };

    class ImageHueSaturation_Node : public NodeInternal
    {
    private:
        image::HueSaturation cfg;

    public:
        ImageHueSaturation_Node()
            : NodeInternal("Hue Saturation")
        {
            inputs.push_back({"Image", "img"});
            outputs.push_back({"Image", "img"});
        }

        void process()
        {
            std::shared_ptr<image::Image> img = std::static_pointer_cast<image::Image>(inputs[0].ptr);
            if (!img || img->size() == 0)
                throw satdump_exception("Hue Saturation requires a valid image!");

            std::shared_ptr<image::Image> out = std::make_shared<image::Image>();
            *out = *img;
            if (out->channels() >= 3)
                image::hue_saturation(*out, cfg);
            outputs[0].ptr = out;
            has_run = true;
        }

        void render() {}

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["hue_saturation_cfg"] = cfg;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            if (!j.is_object())
                return;

            if (j.contains("hue_saturation_cfg"))
                cfg = j["hue_saturation_cfg"].get<image::HueSaturation>();
            else
                cfg = j.get<image::HueSaturation>();
        }
    };
} // namespace satdump