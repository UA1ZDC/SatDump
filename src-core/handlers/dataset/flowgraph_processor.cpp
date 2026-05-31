#include "flowgraph_processor.h"
#include "logger.h"

// TODOREWORK
#include "flowgraph/datasetproc_node.h"
#include "flowgraph/image_nodes.h"
#include "flowgraph/imageproduct_node.h"
#include "imgui/imnodes/imnodes.h"

namespace satdump
{
    namespace handlers
    {
        Flowgraph_DatasetProductProcessor::Flowgraph_DatasetProductProcessor(DatasetHandler *dh, Handler *dp, nlohmann::json p) : DatasetProductProcessor(dh, dp, p)
        {
            // TODOREWORK
            if (ImNodes::GetCurrentContext() == nullptr)
                ImNodes::CreateContext();

            flowgraph.node_internal_registry.emplace("image_product_source", []() { return std::make_shared<ImageProductSource_Node>(); });
            flowgraph.node_internal_registry.emplace("image_product_equation", []() { return std::make_shared<ImageProductExpression_Node>(); });
            flowgraph.node_internal_registry.emplace("image_product_expression", []() { return std::make_shared<ImageProductExpression_Node>(); });
            flowgraph.node_internal_registry.emplace("image_sink", []() { return std::make_shared<ImageSink_Node>(); });
            flowgraph.node_internal_registry.emplace("image_get_proj", []() { return std::make_shared<ImageGetProj_Node>(); });
            flowgraph.node_internal_registry.emplace("image_reproj", []() { return std::make_shared<ImageReproj_Node>(); });
            flowgraph.node_internal_registry.emplace("image_equation", []() { return std::make_shared<ImageExpression_Node>(); });
            flowgraph.node_internal_registry.emplace("image_expression", []() { return std::make_shared<ImageExpression_Node>(); });
            flowgraph.node_internal_registry.emplace("image_hconcat", []() { return std::make_shared<ImageHorizontalConcat_Node>(); });
            flowgraph.node_internal_registry.emplace("image_auto_center_crop", []() { return std::make_shared<ImageAutoCenterCrop_Node>(); });
            flowgraph.node_internal_registry.emplace("image_earth_disk_crop", []() { return std::make_shared<ImageEarthDiskCrop_Node>(); });
            flowgraph.node_internal_registry.emplace("image_align_to_reference", []() { return std::make_shared<ImageAlignToReference_Node>(); });
            flowgraph.node_internal_registry.emplace("image_hue_saturation", []() { return std::make_shared<ImageHueSaturation_Node>(); });
            flowgraph.node_internal_registry.emplace("image_common_normalize", []() { return std::make_shared<ImageCommonNormalize_Node>(); });
            flowgraph.node_internal_registry.emplace("image_handler_sink", [dp]() { return std::make_shared<ImageHandlerSink_Node>(dp); });
            flowgraph.node_internal_registry.emplace("image_equalize", []() { return std::make_shared<ImageEqualize_Node>(); });
            flowgraph.node_internal_registry.emplace("image_source", []() { return std::make_shared<ImageSource_Node>(); });

            flowgraph.node_internal_registry.emplace("dataset_product_source", [this]() { return std::make_shared<DatasetProductSource_Node>(this); });

            if (p.contains("flowgraph"))
                flowgraph.setJSON(p["flowgraph"]);
            if (p.contains("cfg_expression_nodes"))
                cfg_expression_nodes = p["cfg_expression_nodes"].get<std::map<std::string, int>>();
        }

        nlohmann::json Flowgraph_DatasetProductProcessor::getCfg()
        {
            nlohmann::json cfg = DatasetProductProcessor::getCfg();
            cfg["flowgraph"] = flowgraph.getJSON();
            if (!cfg_expression_nodes.empty())
                cfg["cfg_expression_nodes"] = cfg_expression_nodes;
            return cfg;
        }

        bool Flowgraph_DatasetProductProcessor::can_process()
        {
            return true; // TODOREWORK
        }

        void Flowgraph_DatasetProductProcessor::applyParamsToFlowgraph()
        {
            for (auto &entry : cfg_expression_nodes)
            {
                auto param = params.find(entry.first);
                if (param == params.end())
                    continue;
                flowgraph.setNodeConfigValue(entry.second, "expression", param->second.getValue());
            }
        }

        void Flowgraph_DatasetProductProcessor::process(float *progress)
        {
            applyParamsToFlowgraph();
            flowgraph.run();
        }

        void Flowgraph_DatasetProductProcessor::renderUI() { flowgraph.render(); }
    } // namespace handlers
} // namespace satdump
