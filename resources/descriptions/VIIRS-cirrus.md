# Cirrus M9 daytime display

Global histogram equalization of original 16-bit M9 values, restricted to valid sunlit pixels. Missing samples and night pixels are excluded. No white balance, second stretch, gamma adjustment or smoothing. This is an uncalibrated 1.378 µm display at nominal 750 m, not a cloud classification or optical-depth retrieval.

```json
{
  "id": "viirs_cirrus",
  "version": 3,
  "class": "uncalibrated_display",
  "channels": [
    "m9"
  ],
  "reference_channel": "m9",
  "illumination": "day",
  "units": "normalized decoded counts, not K or radiance",
  "resolution": {
    "native_m": 750
  },
  "legend": {
    "RGB": [
      "chm9",
      "chm9",
      "chm9"
    ],
    "processing": {
      "equalize": true
    },
    "NoData": "alpha=0; excluded from histograms",
    "solar_elevation_degrees": ">0"
  },
  "display_method": "Global CDF of valid daytime M9 samples at 16-bit precision, before conversion to PNG; no second stretch."
}
```
