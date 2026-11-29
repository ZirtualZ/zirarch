# Camera research

## Live pipeline

The live phone exposes `/dev/media0` and Exynos FIMC-IS video nodes:

- video101: exynos-fimc-is-ss0
- video102: exynos-fimc-is-ss1
- video110: exynos-fimc-is-30s
- video111: exynos-fimc-is-30c
- video112: exynos-fimc-is-30p
- video130: exynos-fimc-is-i0s
- video131: exynos-fimc-is-i0c
- video132: exynos-fimc-is-i0p
- video150: exynos-fimc-is-dis
- video152: exynos-fimc-is-scp

`media-ctl` and `v4l2-ctl` were absent. A bounded `/dev/video101` read
was stopped after it hung. No setfile, companion or sensor firmware was
found in the live filesystem.

## Result

No safe one-frame capture was proven. No Camera app preview/shutter was
implemented. It needs a verified FIMC-IS pipeline, sensor setfile and
firmware, plus a proven frame source and graphics format.

## Live inventory

`/dev/media0` exists. Live video nodes are Exynos FIMC-IS nodes:

- video101/102: sensor sink/source
- video110/111/112: 30s/30c/30p
- video130/131/132: i0
- video150/152: dis/scp

`media-ctl` and `v4l2-ctl` are now part of prepared rootfs packages.
A live frame read of video101 was hung and was stopped.
