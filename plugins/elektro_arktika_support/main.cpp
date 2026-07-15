#include "core/plugin.h"
#include "logger.h"

#include "elektro_arktika/instruments/msugs/module_msugs.h"
#include "elektro_arktika/lrit/module_elektro_lrit_data_decoder.h"

#include "elektro_arktika/instruments/msugs/msugs_proj.h"

class ElektroArktikaSupport : public satdump::Plugin
{
public:
    std::string getID() { return "elektro_arktika_support"; }

    void init()
    {
        satdump::eventBus->register_handler<satdump::pipeline::RegisterModulesEvent>(registerPluginsHandler);
        satdump::eventBus->register_handler<satdump::projection::RequestSatelliteRaytracerEvent>(provideSatProjHandler);
    }

    //! Provide the MSU-GS scan raytracer. The core only knows normal_single_line/-_old,
    //! manual_single_line_old, normal_per_ifov_old and gcps_timestamps_line, so without this the
    //! type used by elektro_l3_msugs_vis*.json never resolves and GCP computation fails.
    static void provideSatProjHandler(const satdump::projection::RequestSatelliteRaytracerEvent &evt)
    {
        if (evt.id == "normal_single_xy_line")
            evt.r.push_back(std::make_shared<satdump::projection::NormalLineXYSatProj>(evt.cfg));
    }

    static void registerPluginsHandler(const satdump::pipeline::RegisterModulesEvent &evt)
    {
        REGISTER_MODULE_EXTERNAL(evt.modules_registry, elektro_arktika::msugs::MSUGSDecoderModule);
        REGISTER_MODULE_EXTERNAL(evt.modules_registry, elektro::lrit::ELEKTROLRITDataDecoderModule);
    }
};

PLUGIN_LOADER(ElektroArktikaSupport)