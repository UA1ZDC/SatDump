# 11.45µm Thermal IR I5 (Uncalibrated)

This is an uncalibrated display product, not brightness temperature, radiance, cloud height or a quantitative classification.

Recipe and legend:
```json
{
  "id": "viirs_i5_ir",
  "version": 2,
  "class": "uncalibrated_display",
  "channels": [
    "i5"
  ],
  "reference_channel": "i5",
  "illumination": "all",
  "units": "normalized decoded counts, not K or radiance",
  "resolution": {
    "native_m": 375
  },
  "legend": {
    "RGB": [
      "1-chi5",
      "1-chi5",
      "1-chi5"
    ],
    "processing": {
      "individual_equalize": true
    },
    "NoData": "alpha=0; excluded from histograms",
    "solar_elevation_degrees": "any"
  }
}
```

Histogram operations ignore transparent pixels, preserve valid black pixels and never modify alpha. Their order follows SatDump: equalize, individual equalize, white balance, normalize, invert. Transfer knots are recorded with each rendered result. Daytime products are transparent at night. Night DNB is transparent in daylight. Resolution describes native samples; resampling does not increase physical information.
