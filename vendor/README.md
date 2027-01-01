# Vendored Blood UI packages

`ui`, `ui.app` and the `ui.*` packages they need, copied from Blood 0.0.26 (<https://github.com/anomalyco/blood>, `pkg/ui*`, commit `5e39bf1df33b6f948a10ad29dc8060682bf0233d`) under the MIT licence in `LICENSE`.

They live here because Bloodify changes how the Windows host uses the graphics card and memory, which the packages do not expose. Left out of the copy: tests, examples, smoke programs, shell scripts and agent notes. The manifests name the workspace copies instead of the released packages.

The first commit that adds this folder holds the files as released. Every later change is ours, so this lists them all:

```sh
git log --oneline -- vendor
```

What they change, in `ui/win` unless it says otherwise:

- A standard window is drawn with the processor (`soft_win.c`), so the app loads no graphics driver and uses no graphics memory. The window is cut into tiles of 64 pixels; a tile is drawn again only when the hash of what shows in it changes, and a scrolled list copies the tiles that only moved. That copy needs moves of whole pixels, so the renderer places everything by the window's scale and not by its size in rounded points. Solid areas, vertical gradients and shadows are drawn by rows; the pixel functions only draw edges and the other shapes. The pixel functions follow `shaders.hlsl`, so change both together. Colours differ from the graphics card by at most 1 in 255, or 2 in a few pixels.
- `WM_NCACTIVATE` goes to Windows through `def_window_proc_frameless`, as the title and the icon already did. Otherwise Windows can draw its classic frame over the window, and without a swap chain nothing covers it.
- `BLOOD_UI_RENDERER=gpu` draws with Direct3D instead, for a comparison or to look into a drawing bug. The points below about the device apply to that path.
- The device and the buffers of a standard window are made on another thread (`gpu_prepare`) while the window, the fonts and the first layout get ready. `gpu_join` waits for them. The swap chain stays on the window's thread, because DXGI can send it messages.
- A window hidden or minimized for three seconds releases its device, buffers and textures (`ui_gpu_suspend`). `WM_QUERYOPEN` and `set_visible` rebuild them from the CPU copies of the images and the last frame.
- Only panels and overlays use DirectComposition. A standard window paints every pixel, so it draws straight to its swap chain.
- Pipelines are compiled at the same time, and those for vibrancy, ClearType and DirectComposition only when a frame needs them.
- Two frame slots and two swap chain buffers instead of three, and room for 16,384 glyphs a frame.
- The first frame waits for one composition pass instead of two.
- A window starts with empty frame buffers (`FrameBuffers.empty`, in `ui/window/core.blood`) that grow to what it draws, instead of room for the largest frame.
- The glyph atlas reserves its 4 MB and takes memory only for the rows that hold glyphs. Direct3D copies it whole, so that path still takes all of it.
- `Runner.rect_of`, in `ui.app`, says where a node was last shown, so a page can wait to load what is far below.

To move to a new Blood release, copy the packages again in a commit of their own and reapply those changes. Offer upstream whatever is useful to others.
