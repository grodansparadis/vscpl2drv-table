# Build the driver from source

The driver is built with CMake 3.16 or later and a C++20 compiler. [SQLite](https://www.sqlite.org) (the amalgamation, compiled in), [mongoose](https://github.com/cesanta/mongoose) (the websocket server, with its own TLS), [spdlog](https://github.com/gabime/spdlog), [nlohmann/json](https://github.com/nlohmann/json) and the VSCP headers are fetched by CMake (`FetchContent`), each at a fixed version and checked: no other library is needed, on any system. pandoc makes the man page (Linux, macOS); without it the man page is skipped.

## Linux and the Raspberry Pi

```bash
sudo apt install build-essential cmake git pandoc
git clone https://github.com/grodansparadis/vscpl2drv-table.git
cd vscpl2drv-table
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build
sudo cmake --install build
```

`./build-unix.sh` does the same as a debug build. Packages: `cd build && cpack -G DEB` (or `TGZ`).

### Cross-compiling for the Raspberry Pi

On a Debian bookworm PC (the base of Raspberry Pi OS 12), for 64-bit Raspberry Pi OS (arm64):

```bash
sudo apt install cmake pandoc g++-aarch64-linux-gnu
cmake -S . -B build-arm64 -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
  -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
  -DCPACK_DEBIAN_PACKAGE_ARCHITECTURE=arm64
cmake --build build-arm64 --parallel
cpack --config build-arm64/CPackConfig.cmake -G DEB -B build-arm64/packages
```

For 32-bit Raspberry Pi OS (armhf) use `g++-arm-linux-gnueabihf`, `arm-linux-gnueabihf` and `CMAKE_SYSTEM_PROCESSOR=armv7l`. The tests run on the PC with QEMU (`qemu-user-static`): `qemu-aarch64-static -L /usr/aarch64-linux-gnu build-arm64/test-table build-arm64/libvscpl2drv-table.so`. The CI builds both this way.

## Windows

With Visual Studio 2022 (the "Desktop development with C++" workload) and CMake:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release
cd build && cpack -G ZIP -C Release
```

## macOS

With the Xcode command line tools (`xcode-select --install`) and CMake (`brew install cmake`):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build --parallel
ctest --test-dir build
```

## The tests

The build makes *test-table*. It checks the decoding of every kind of measurement event (each coding, the zone classes, Level I over Level II, the Level II string and floating point classes), the time and duration formats, the three table types, the statistics (against values worked out by hand), the intervals, *max-age*, and the commands with answers cut to fit an HLO event. Then it loads the driver through the Level II driver API and checks that values go into the right tables (class, type, sensor, GUID with a mask, minimum interval, dead band, scale and offset), the HLO commands, paging through a long answer, the websocket (the token, queries, a subscription that gets each new value, clearing), that 100 000 events are stored quickly, that the values are still there after a restart, and that bad configurations are refused. It takes a few seconds:

```bash
build/test-table build/libvscpl2drv-table.so
```

It prints the time each event takes and how many are stored a second, see [How fast is it?](./faq.md#how-fast-is-it).

[filename](./bottom-copyright.md ':include')
