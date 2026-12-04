# Releasing firmware

There are two kinds of releases.

## The library

This repository is a library: a tag `vX.Y.Z` on `release/v3` (or `vX.Y.Z-rc.N` on a feature branch while it is being tested) starts the release workflow, which runs the host tests, builds the test project and creates a **draft release with release notes, without binaries**. Check the notes and publish the draft. Device repositories then pin the new tag in `lib_deps`.

## A device firmware

A device repository (for example the [living room module](https://github.com/energiegedrag-nl/needforheat-living-room-module-firmware)) publishes the binaries:

1. Pin the library tag in `lib_deps` of `platformio.ini` and merge that to the release branch.
2. Tag the commit with a [semantic version](https://semver.org) prefixed with `v` (`v2.0.0`, or `v2.0.0-rc.15` for a release candidate) and push the tag:
    ```shell
    git tag -a v2.0.0 -m "Living room module v2.0.0 (generic v3.5.0)"
    git push origin v2.0.0
    ```
    Over-the-air updates compare these versions: a tag that is not a semantic version breaks them. A release candidate must sort below its release (`v1.2.0-rc.22` sorts below `v1.2.0`, so after `v1.2.0` the next candidate is `v1.3.0-rc.1`).
3. The release workflow builds each environment and creates a **draft release** with a zip per environment (`<repository>_<ENVIRONMENT>_<tag>.zip`) containing `bootloader.bin`, `partitions.bin`, `ota_data_initial.bin` and `firmware.bin`.
4. Check the draft: title, notes (which library version, what changed, what to test), the attached zip. Publish it as a *pre-release* for a test on devices, or as a release.

Within six hours the [Cockpit's firmware mirror](https://github.com/energiegedrag-nl/energiegedrag-cockpit#deploying) picks up the published release: it checks the zip against the SHA-256 GitHub reports and derives the flash offsets, and the flash station offers it. Devices with over-the-air updates enabled install a newer *release* (not a pre-release) at their next check.
