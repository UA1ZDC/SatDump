#include "flowgraph_processor.h"
#include "logger.h"

// TODOREWORK
#include "flowgraph/register_image_nodes.h"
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

            registerImageNodes(flowgraph, dp);
            flowgraph.node_internal_registry.insert({"dataset_product_source", {"Dataset Product Source", [this]() { return std::make_shared<DatasetProductSource_Node>(this); }}});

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
