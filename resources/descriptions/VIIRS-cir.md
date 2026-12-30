# CIR (Color Infrared)

This is an uncalibrated display product, not brightness temperature, radiance, cloud height or a quantitative classification.

Recipe and legend:
```json
{
  "id": "viirs_cir",
  "version": 2,
  "class": "uncalibrated_display",
  "channels": [
    "i2",
    "i1",
    "m4"
  ],
  "reference_channel": "i2",
  "illumination": "day",
  "units": "normalized decoded counts, not K or radiance",
  "resolution": {
    "output_grid_nominal_m": 375,
    "RGB_native_m": [
      375,
      375,
      750
    ]
  },
  "legend": {
    "RGB": [
      "chi2",
      "chi1",
      "chm4"
    ],
    "processing": {
      "individual_equalize": true
    },
    "NoData": "alpha=0; excluded from histograms",
    "solar_elevation_degrees": ">0"
  }
}
```

Histogram operations ignore transparent pixels, preserve valid black pixels and never modify alpha. Their order follows SatDump: equalize, individual equalize, white balance, normalize, invert. Transfer knots are recorded with each rendered result. Daytime products are transparent at night. Night DNB is transparent in daylight. Resolution describes native samples; resampling does not increase physical information.
