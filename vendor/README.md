# Vendored Blood UI packages

`ui`, `ui.app` and the `ui.*` packages they need, copied from Blood 0.0.26 (<https://github.com/anomalyco/blood>, `pkg/ui*`, commit `5e39bf1df33b6f948a10ad29dc8060682bf0233d`) under the MIT licence in `LICENSE`.

They live here because Bloodify changes how the Windows host uses the graphics card and memory, which the packages do not expose. Left out of the copy: tests, examples, smoke programs, shell scripts and agent notes. The manifests name the workspace copies instead of the released packages.

The first commit that adds this folder holds the files as released. Every later change is ours, so this lists them all:

```sh
git log --oneline -- vendor
```

What they change, all in `ui/win`:

- The device and the buffers of a standard window are made on another thread (`gpu_prepare`) while the window, the fonts and the first layout get ready. `gpu_join` waits for them. The swap chain stays on the window's thread, because DXGI can send it messages.
- A window hidden or minimized for three seconds releases its device, buffers and textures (`ui_gpu_suspend`). `WM_QUERYOPEN` and `set_visible` rebuild them from the CPU copies of the images and the last frame.
- Only panels and overlays use DirectComposition. A standard window paints every pixel, so it draws straight to its swap chain.
- Pipelines are compiled at the same time, and those for vibrancy, ClearType and DirectComposition only when a frame needs them.
- Two frame slots and two swap chain buffers instead of three, and room for 16,384 glyphs a frame.
- The first frame waits for one composition pass instead of two.

To move to a new Blood release, copy the packages again in a commit of their own and reapply those changes. Offer upstream whatever is useful to others.
