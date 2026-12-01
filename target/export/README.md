# Kodanuki

A spectral path tracer for scenes written as signed distance fields
(`.sdf`). It needs Linux on an x86-64 with AVX2, `python3` 3.11 or
newer and `make`. The viewer also needs a window, a GPU with a Vulkan
1.3 driver that maps host memory (`VK_EXT_external_memory_host`), and
`glslc` on the `PATH` for scenes with patterns (without it they show
flat colours); it carries its SDL3 in `bin/`.

Set the scene and the config in the `Makefile`, then:

```
make render   draw the scene to output/<scene>.ppm (graded) and .pfm (linear)
make viewer   fly through the scene in a window, on the GPU
make clean    delete output/
```

`target/configs/render_final.toml` draws final frames without the biased
plugins, `render_fast.toml` quick ones with them. A config's `[plugins]`
lists every plugin, `true` or `false`. In the viewer W, A, S, D move,
Space and Ctrl rise and sink, Shift is faster, the right mouse button
turns the view, the wheel scales the speed and C returns to the scene's
camera; P pauses the clip and the arrows step it; R loads the scene
file again (so does saving it) and Escape quits.
