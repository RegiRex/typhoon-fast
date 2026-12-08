# Vulkan under the renderer

Every game built here draws with Vulkan (Tanner's direction, 2026-12-04), on Linux and Android.
OpenGL stays as a setting ("Graphics" in the menu and in the Android app, or `WIIKIT_RENDERER=gl`).
First in Pandora's Tower; The Last Story's wiikit is older and comes next.

## How it works

wiikit's renderer (`video.cpp`) turns the game's GX commands into OpenGL 4.5 calls, made through
function pointers (`gl.h`). On Android, `gles.cpp` puts OpenGL ES under those pointers. `vkgl.cpp` here
puts Vulkan under them: each OpenGL function the renderer uses is a function that records Vulkan commands.
So the renderer, the shader generator (the TEV as GLSL), the shader list, Unlock Frame Cap and frame
generation are the same code whichever draws, and a fix to one is a fix to all.

| OpenGL | Vulkan, in vkgl.cpp |
|---|---|
| a program linked | the generated GLSL rewritten for Vulkan and compiled to SPIR-V by glslang, on worker threads |
| blend, depth, cull, colour mask, primitive | a pipeline, made the first time a draw needs it, kept on disk (`vulkan-pipelines.bin` in the shader cache) |
| uniform blocks rewritten between draws | each draw's blocks copied to fresh room in a ring, bound by offset |
| framebuffers | render passes, begun when a draw needs one, ended by copies and read-backs |
| texture uploads | a command buffer that runs before the frame's drawing |
| fences | the number of the batch of commands they were made in |
| SDL_GL_SwapWindow | a swapchain: the picture is copied to the window's image and shown |

The shader cache keeps SPIR-V (`shadercache/`, named by a hash that includes the device and "vulkan"),
so a program compiles once per machine. `wiikit-pandora-vulkan.patch` adds the choice of renderer,
the Vulkan window, and the swap to video.cpp; `fetch.sh` gets glslang 15.1.0 and Vulkan's headers
(source, about 20 MB in `.cache/`) the first time a build needs them.

Differences from OpenGL: where a device has no logic ops (most phones), the nearest blend, as on
OpenGL ES; where it has no dual-source blending, the alpha written to the EFB is the one blended with.

## Checking it without a game

    vulkan/test/run.sh

draws eleven hand-made GX scenes (colours, depth, culling, blending, logic ops, textures, an EFB copy
drawn back, every primitive, channel masks and partial clears, scissor and viewport, 6 000 draws in a
frame) with OpenGL and with Vulkan, and compares what the game would read back: the EFB's colour and
depth and an EFB copy. 2026-12-04, Mesa's software drivers (llvmpipe, lavapipe): the same in every pixel,
at 1x and 2x, but for a slanted line strip (lines are drawn by slightly different rules). No errors from
Vulkan's validation layer. All 1 569 programs of Pandora's Tower's shader list compile and draw
(`SCENES_SHADER_LIST=pandora-tower/shaderlist.txt vulkan/test/run.sh`).

## Settings for testing

| Variable | What it does |
|---|---|
| `WIIKIT_RENDERER=gl` or `vulkan` | which draws, over the settings |
| `WIIKIT_VK_GPU=N` | the Nth graphics card Vulkan lists (they are in the log) |
| `WIIKIT_VK_VALIDATE=1` | Vulkan's validation layer, where installed (slow) |
| `WIIKIT_VK_PRESENT=N` | the swapchain's present mode (0 immediate, 1 mailbox, 2 fifo) |
| `WIIKIT_VK_NO_DUAL=1`, `WIIKIT_VK_NO_LOGIC=1` | as on a device without dual-source blending or logic ops |
| `WIIKIT_VK_BLOCKS=xf`, `all` or `uniform` | which uniform blocks go to the shaders as storage buffers (default XF only: Adreno was 40% faster so) |
| `WIIKIT_VK_NO_STAMPS=1`, `WIIKIT_VK_ONE_SUBMIT=1` | no GPU timestamps in the `vkgpu:` lines; the frame and the turn in one submission, as before |
| `WIIKIT_VK_DRIVER_DIR`, `WIIKIT_VK_DRIVER_NAME`, `WIIKIT_VK_HOOK_DIR` | Android: load that Vulkan driver with libadrenotools (the app sets these from its "Vulkan driver" setting) |

### Another Vulkan driver on Android

Put a driver's .zip, as made for AdrenoTools (for example Mesa's Turnip from K11MCH1/AdrenoToolsDrivers), in
`Typhoon/drivers` on the device's storage. The app's settings then list it under "Vulkan driver"; "The device's own"
is the default. The chosen .zip is unpacked into the app's own storage and loaded for this app only, without root.
The log says which driver started (`vulkan: the driver ...`) or that it fell back to the device's own.

On Linux with an NVIDIA card, the menu's "Graphics card" picks the Vulkan device too.
