# Kodanuki

A spectral path tracer for scenes written as signed distance fields
(`.sdf`). It needs Linux on an x86-64 with AVX2, `python3` 3.11 or
newer and `make`.

Set the scene and the config in the `Makefile`, then:

```
make render   draw the scene to output/<scene>.ppm (graded) and .pfm (linear)
make clean    delete output/
```

`target/configs/render_final.toml` draws final frames without the biased
plugins, `render_fast.toml` quick ones with them. A config's `[plugins]`
lists every plugin, `true` or `false`.
