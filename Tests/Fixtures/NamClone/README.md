# NAM clone fixture

`NamCloneQuality` plays a real trained clone through the plugin and compares it to
the NAM trainer's own render of the same file.

- `clone.nam`: the "VS100 Chuck" capture, trained on 2026-12-19. It packs the light
  (3-channel) and full (8-channel) networks. The trainer reported a validation ESR of 0.0019.
- `dry.wav`: three seconds of synthetic plucked strings, 48 kHz mono.
- `reference-full.wav`, `reference-light.wav`: `dry.wav` rendered by
  `neural-amp-modeler` 0.13.0, one file per network.

The test checks that the plugin plays the clone faithfully. It does not measure the
clone against the real amp, because the original capture is not in the repository.

To rebuild the audio files after replacing `clone.nam`:

    pip install neural-amp-modeler==0.13.0
    python Tests/Fixtures/NamClone/render_reference.py Tests/Fixtures/NamClone/clone.nam Tests/Fixtures/NamClone
