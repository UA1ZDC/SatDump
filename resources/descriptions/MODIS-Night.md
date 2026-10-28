# MODIS Night Microphysics — Satpy night_fog recipe

Recipe `modis_night_fog_satpy`, version 1. Brightness temperature in kelvin, AQUA MODIS thermal channels. The product retains its user-facing Night Microphysics name but explicitly records the selected MODIS recipe.

| Component | Input | Minimum | Maximum | Gamma |
|---|---|---:|---:|---:|
| Red | BT32 − BT31 (12.02 − 11.03 µm) | −4 K | +2 K | 1 |
| Green | BT31 − BT20 (11.03 − 3.75 µm) | 0 K | 6 K | 2 |
| Blue | BT31 (11.03 µm) | 243 K | 293 K | 1 |

For each component: `output = clamp((input − minimum)/(maximum − minimum), 0, 1)^(1/gamma)`.
Clamp before gamma. No scene-dependent stretch or automatic contrast.

All pixels with available calibrated inputs are displayed; no time-of-day alpha exclusion. In this SatDump revision the `sun_angle` conversion returns solar elevation, not zenith angle. Solar elevation does not control the alpha mask. Unavailable/nonpositive required BT is transparent. Solar reflection contaminates channel 20 by day; daytime output must not be interpreted as nighttime microphysics. Horizon-adjacent pixels require caution because of solar-position and refraction approximations.

This is a qualitative cloud/fog RGB, not fog probability or cloud-phase classification. Low cloud/fog and other cloud types require interpretation using all three components and context. Use the three-component legend above, not a scalar colour scale. Legends belong outside the georeferenced raster; retain scientific BT separately from normalized RGB.

Reference implementation: [Satpy MODIS composites](https://github.com/pytroll/satpy/blob/main/satpy/etc/composites/modis.yaml), `night_fog`, and [generic enhancements](https://github.com/pytroll/satpy/blob/main/satpy/etc/enhancements/generic.yaml), `night_fog_default`. Copies retrieved on 2026-10-28 are archived with hashes in the test package. This replaces the former unsubstantiated AHI ranges; it does not assert all sensors use identical thermal responses.
