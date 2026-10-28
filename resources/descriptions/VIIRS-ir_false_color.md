# AVHRR 543b IR False Color

This is an uncalibrated display product, not brightness temperature, radiance, cloud height or a quantitative classification.

Recipe and legend:
```json
{
  "id": "viirs_ir_false_color",
  "version": 2,
  "class": "uncalibrated_display",
  "channels": [
    "m16",
    "m15",
    "m12"
  ],
  "reference_channel": "m16",
  "illumination": "all",
  "units": "normalized decoded counts, not K or radiance",
  "resolution": {
    "native_m": 750
  },
  "legend": {
    "RGB": [
      "chm16",
      "chm15",
      "chm12"
    ],
    "processing": {
      "individual_equalize": true,
      "invert": true
    },
    "NoData": "alpha=0; excluded from histograms",
    "solar_elevation_degrees": "any"
  }
}
```

Histogram operations ignore transparent pixels, preserve valid black pixels and never modify alpha. Their order follows SatDump: equalize, individual equalize, white balance, normalize, invert. Transfer knots are recorded with each rendered result. Daytime products are transparent at night. Night DNB is transparent in daylight. Resolution describes native samples; resampling does not increase physical information.
