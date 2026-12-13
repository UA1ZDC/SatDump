#pragma once

#include "../../image/image_handler.h"
#include "../dataset_product_handler.h"
#include "flowgraph.h"

namespace satdump
{
    class ImageHandlerSink_Node : public NodeInternal
    {
    private:
        handlers::Handler *ptr;
        std::string name;

    public:
        ImageHandlerSink_Node(handlers::Handler *ptr) : NodeInternal("Image Handler Sink"), ptr(ptr) { inputs.push_back({"Image", "img"}); }

        void process()
        {
            std::shared_ptr<image::Image> img_pro = std::static_pointer_cast<image::Image>(inputs[0].ptr);

            auto handler = std::make_shared<handlers::ImageHandler>(*img_pro);
            if (!name.empty())
                handler->setName(name);
            ptr->addSubHandler(handler);

            has_run = true;
        }

        void render()
        {
            ImGui::SetNextItemWidth(200 * ui_scale);
            ImGui::InputText("Name", &name);
        }

        nlohmann::json to_json()
        {
            nlohmann::json j;
            j["name"] = name;
            return j;
        }

        void from_json(nlohmann::json j)
        {
            if (j.contains("name"))
                name = j["name"];
        }
    };
} // namespace satdump
