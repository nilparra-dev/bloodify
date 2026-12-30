# Vendored Blood UI packages

`ui`, `ui.app` and the `ui.*` packages they need, copied from Blood 0.0.26 (<https://github.com/anomalyco/blood>, `pkg/ui*`, commit `5e39bf1df33b6f948a10ad29dc8060682bf0233d`) under the MIT licence in `LICENSE`.

They live here because Bloodify changes how the Windows host uses the graphics card and memory, which the packages do not expose. Left out of the copy: tests, examples, smoke programs, shell scripts and agent notes. The manifests name the workspace copies instead of the released packages.

The first commit that adds this folder holds the files as released. Every later change is ours, so this lists them all:

```sh
git log --oneline -- vendor
```

To move to a new Blood release, copy the packages again in a commit of their own and reapply those changes. Offer upstream whatever is useful to others.
