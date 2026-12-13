#pragma once

#include "datasetproc_node.h"
#include "image_nodes.h"
#include "imageproduct_node.h"

namespace satdump
{
    namespace handlers
    {
        // Old dataset presets and the standalone editor use identical node IDs and port types.
        inline void registerImageNodes(Flowgraph &flowgraph, Handler *sink)
        {
            flowgraph.node_internal_registry.insert({"image_product_source", {"Image Product Source", []() { return std::make_shared<ImageProductSource_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_product_expression", {"Image Product Expression", []() { return std::make_shared<ImageProductExpression_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_sink", {"Image Sink", []() { return std::make_shared<ImageSink_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_get_proj", {"Image Get Projection", []() { return std::make_shared<ImageGetProj_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_reproj", {"Reproject Image", []() { return std::make_shared<ImageReproj_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_equation", {"Image Equation", []() { return std::make_shared<ImageExpression_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_handler_sink", {"Image Handler Sink", [sink]() { return std::make_shared<ImageHandlerSink_Node>(sink); }}});
            flowgraph.node_internal_registry.insert({"image_equalize", {"Equalize Image", []() { return std::make_shared<ImageEqualize_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_source", {"Image Source", []() { return std::make_shared<ImageSource_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_overlay", {"Overlay Image", []() { return std::make_shared<ImageOverlay_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_set_alpha", {"Image Set Alpha", []() { return std::make_shared<ImageSetAlpha_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_product_equation", {"Image Product Equation", []() { return std::make_shared<ImageProductExpression_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_expression", {"Image Expression", []() { return std::make_shared<ImageExpression_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_hconcat", {"Horizontal Image Concat", []() { return std::make_shared<ImageHorizontalConcat_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_auto_center_crop", {"Auto Center Crop", []() { return std::make_shared<ImageAutoCenterCrop_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_earth_disk_crop", {"Earth Disk Crop", []() { return std::make_shared<ImageEarthDiskCrop_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_align_to_reference", {"Align To Reference", []() { return std::make_shared<ImageAlignToReference_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_hue_saturation", {"Hue/Saturation", []() { return std::make_shared<ImageHueSaturation_Node>(); }}});
            flowgraph.node_internal_registry.insert({"image_common_normalize", {"Common Normalize", []() { return std::make_shared<ImageCommonNormalize_Node>(); }}});
        }
    } // namespace handlers
} // namespace satdump
