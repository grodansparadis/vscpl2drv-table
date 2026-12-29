# Changes in vscpl2drv-table

Every change that goes into a release is listed here, newest release first.
Add each change under **Unreleased** when it is made. When a release is
tagged, rename **Unreleased** to the version and date, and start a new
**Unreleased** section above it.

## v2026.12.6 - 2026-12-29

- Packages: the Raspberry Pi packages (cross-built) have their Depends (libc6, libgcc-s1, libstdc++6), and the CI checks the glibc version against the library. The Debian packages are also in the VSCP apt repository, https://apt.vscp.org
- CI: a version tag makes the release, with the changes, all packages and their checksums, and the PDF manual (`.github/workflows/release.yml`; run by hand it is a dry run)
- Docs: link to the documentation at the top of the README
- vscp library b77097bc: VSCP event dates read from JSON and XML were one month late, and the legacy JSON key `vscpObId` is read
- The driver is rewritten and builds with CMake on Linux (also the Raspberry Pi, 32-bit and 64-bit), Windows and macOS (one library for Apple silicon and Intel), with packages for each from the CI: Debian packages for amd64, arm64 and armhf, a tar.gz for Linux, a ZIP for Windows and a tar.gz for macOS. The autotools build, the old Linux and Windows code and the vscp submodule are removed: CMake fetches what is needed, at fixed versions.
- Tables in SQLite (built in): dynamic, rolling (the old "static") and max, with max-age, filled from every measurement class and coding, with filters on class, type, sensor index, unit, index, zone, subzone and GUID (with a mask), and a minimum interval, dead band, only changes, scale and offset.
- Commands as HLO events and over a websocket (ws or wss, with a token): list, info, get, last, stats (count, min, max, mean, median, quartiles, standard deviation, variance, sum, first, last), buckets (intervals) and clear. Long HLO answers are paged. Websocket clients can subscribe to new values.
- New values are written together each commit-interval; more than 100 000 values a second.
- A test program (test-table) that also runs on the Raspberry Pi builds under QEMU, and a manual with docsify on GitHub Pages and as a PDF.

- Replaced the external README logo with a locally included, attributed VSCP logo.
- The vscp submodule (vscp) points to the latest vscp master (d75d4f5c6)
- Fixed typos (9cfd4db)
- Fixed some typos (bfcf890)
- Initial code (58c0599)
- Fixed docs (cd2fd5e)
- Added build instructions (2bbbb5d)
- FRixed new command syntax (12d69dd)
- Fixed  README (d35f61b)
- Added some initiasl info to the readme (6de201d)
- Added submodule (da7535d)
- Initial commit (2f746c7)
