# MODIS Dust RGB

Recipe `modis_dust_eumetsat`, version 2. Brightness temperature in kelvin, AQUA MODIS thermal channels.

| Component | Input | Minimum | Maximum | Gamma |
|---|---|---:|---:|---:|
| Red | BT32 − BT31 (12.02 − 11.03 µm) | −4 K | +2 K | 1 |
| Green | BT31 − BT29 (11.03 − 8.55 µm) | 0 K | 15 K | 2.5 |
| Blue | BT31 (11.03 µm) | 261 K | 289 K | 1 |

For each component: `output = clamp((input − minimum)/(maximum − minimum), 0, 1)^(1/gamma)`.
Clamp before gamma. No scene-dependent stretch, histogram equalization or automatic contrast.
Pixels with invalid required BT, or BT outside the open interval (0, 500) K, are transparent. Applicable by day and night.

This RGB is an interpretation aid, not a quantitative dust concentration product. Magenta/pink can indicate dust; cloud, surface and humidity contributions must also be considered. Colour is determined by three different physical components, so a single scalar colour bar would be misleading. Use the component legend above.

The rendering engine quantizes normalized input channels to 16 bits; scientific BT values must be exported separately without this normalization. Archive this recipe, calibration provenance and geometry with the product. Draw legends outside the georeferenced raster.

Reference: [CIRA, MSG-based RGB Dust](https://rammb2.cira.colostate.edu/research/goes-r/proving_ground/cira_product_list/msg-based_rgb_dust_product/). MODIS channel mapping agrees with the Satpy MODIS dust composite. Sensor spectral responses differ; the current test validates implementation and archived samples, not equivalence to an independently certified NASA L1B product.
