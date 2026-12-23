# The Linux machine the tests run on (tests.yml's linux jobs), and the same
# by hand:
#
#   docker build -t blit-ci -f .github/ci/linux.Dockerfile .github/ci
#   docker run --rm -v "$PWD:/src" -w /src blit-ci .github/ci/linux.sh build
#   docker run --rm -v "$PWD:/src" -w /src blit-ci .github/ci/linux.sh test 1 4
#
# Ubuntu 26.04 for the libraries and the tools the suites drive (Arm's GNU
# toolchain, QEMU, gdb-multiarch, Icarus, Verilator, Yosys, poppler, C-Vise), with
# GCC 16 from the GCC project's own image: Ubuntu's g++-16 is a snapshot
# from before the release, without all of C++26's library that blit uses.
# Mesa's lavapipe is the Vulkan device (no GPU on CI): what --software
# picks on a machine that has one. SDL3 is built from its sources at the
# release blit is released with (3.4.20, as packaging/linux/build.sh and the
# Mac release build it), not Ubuntu's. Weston, headless, is the Wayland
# compositor tests/xwindows.py opens real windows on, as well as Xvfb.
# The tools behind the suites' "real tool" cases are all here (perf, rr,
# QEMU for RISC-V, GHDL, openFPGALoader, Jupyter's kernel, Hypothesis,
# pyarrow, uv, PostgreSQL, Rust, Node with Vitest and Jest), so that those cases run rather than skip: .github/ci/ctest.py
# fails a case on its expected list that skips (BLIT_CI_EXPECT).
#
# Both by their whole names (Podman, on the Arch box, knows no short ones)
# and by digest: a tag moves, and this file's hash is the image's
# tag (.github/actions/linux-image), so a new digest here builds a new one.
FROM docker.io/library/gcc:16@sha256:05005d4d1cb504925eb8241930b9fb8c8ade4b09d031b14943781391d6086cde AS gcc

FROM docker.io/library/ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake ninja-build pkg-config ccache git ca-certificates curl file xxd xz-utils make procps less bsdextrautils locales tzdata \
      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev \
      libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev libdecor-0-dev weston \
      libfreetype-dev libfontconfig-dev zlib1g-dev libvulkan-dev mesa-vulkan-drivers vulkan-tools \
      libpng-dev libturbojpeg0-dev libgif-dev libwebp-dev librsvg2-dev libcairo2-dev libpoppler-glib-dev \
      fonts-dejavu-core xvfb \
      python3 python3-venv python3-pip python3-pytest python3-coverage python3-numpy python3-h5py python3-openpyxl \
      python3-tqdm python3-matplotlib python3-debugpy python3-hypothesis python3-ipykernel python3-jupyter-client \
      gdb gdb-multiarch gcc-arm-none-eabi libnewlib-arm-none-eabi binutils-arm-none-eabi \
      gcc-riscv64-unknown-elf qemu-system-arm qemu-system-misc qemu-system-riscv qemu-utils \
      iverilog verilator yosys tcl ngspice ghdl openfpgaloader \
      linux-perf rr \
      postgresql postgresql-client libnss-wrapper \
      clang lld llvm lldb libclang-rt-dev zsh poppler-utils cvise \
    && rm -rf /var/lib/apt/lists/* \
    && sed -i 's/^# *en_US.UTF-8/en_US.UTF-8/' /etc/locale.gen && locale-gen
# perf: Ubuntu 26.04's linux-perf, a perf that runs on any kernel (the
# runner's included), not linux-tools' wrapper that looks for the one built
# for the running kernel.
RUN perf --version
# pyarrow (tests/drive/data.py's Parquet through Python) and uv (the
# debugger's live pytest and debugpy cases), not packaged.
RUN pip install --break-system-packages --no-cache-dir pyarrow uv
# cocotb, for the Tests tab's cocotb runner (tests/drive/testing.py's
# test_cocotb runs a real testbench under Icarus, and debugs it).
RUN pip install --break-system-packages --no-cache-dir cocotb
# mutmut, for mutation testing (tests/drive/testing.py runs it for real; its
# click newer than Debian's, so beside it rather than over it).
RUN pip install --break-system-packages --no-cache-dir --ignore-installed mutmut
COPY --from=gcc /usr/local/ /usr/local/
# (Its libstdc++ found by the programs the tests build that do not link it
# in: /usr/local/lib64 is not where Ubuntu's loader looks.)
RUN echo /usr/local/lib64 > /etc/ld.so.conf.d/gcc-16.conf && ldconfig \
    && g++ --version | head -1 && test "$(command -v g++)" = /usr/local/bin/g++
# SDL3 3.4.20 at its release's commit: the video and events blit uses.
ARG SDL=f00dc919ca35b9756316e86c4777392de442f9b2
RUN mkdir /tmp/sdl && cd /tmp/sdl && git init -q && git remote add origin https://github.com/libsdl-org/SDL \
    && git fetch -q --depth 1 origin "$SDL" && git checkout -q FETCH_HEAD \
    && cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local \
       -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
       -DSDL_AUDIO=OFF -DSDL_CAMERA=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_HIDAPI=OFF -DSDL_SENSOR=OFF -DSDL_POWER=OFF >/dev/null \
    && cmake --build build && cmake --install build >/dev/null && ldconfig && cd / && rm -rf /tmp/sdl \
    && pkg-config --modversion sdl3
# sv-bugpoint, for "Reduce this failure" on SystemVerilog (tests/drive/locate.py's
# test_reduce_with_sv_bugpoint; C-Vise, its C test, is Ubuntu's): not
# packaged, so built at a fixed commit, Slang with it.
ARG SV_BUGPOINT=1712fd15b5b90ced6988e2ae76d21339d32a1239
RUN mkdir /tmp/svb && cd /tmp/svb && git init -q && git remote add origin https://github.com/antmicro/sv-bugpoint \
    && git fetch -q --depth 1 origin "$SV_BUGPOINT" && git checkout -q FETCH_HEAD \
    && cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build --target sv-bugpoint \
    && install -m 755 build/sv-bugpoint /usr/local/bin/ && cd / && rm -rf /tmp/svb && sv-bugpoint --help | head -1
# Coz, for "Profile with Coz" (tests/drive/profviews.py's
# test_causal_profiling_with_coz runs a real causal profile): not packaged
# for Ubuntu, so built at a fixed commit (0.2.5's), with the LIEF and
# libelfin its build fetches. It installs coz (a Python script), libcoz.so
# and coz.h under /usr/local.
ARG COZ=63f83f4f053bbea30009fab970e8000215299047
RUN mkdir /tmp/coz && cd /tmp/coz && git init -q && git remote add origin https://github.com/plasma-umass/coz \
    && git fetch -q --depth 1 origin "$COZ" && git checkout -q FETCH_HEAD \
    && cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local >/dev/null && cmake --build build \
    && cmake --install build >/dev/null && ldconfig && cd / && rm -rf /tmp/coz \
    && coz --version && test -f /usr/local/include/coz.h
# Rust, for tests/drive/rust.py, which builds, tests and debugs a real crate:
# its own release (rustc, cargo, rust-analyzer, which Ubuntu has not
# packaged, and the debuggers' scripts for its types), by checksum.
ARG RUST=1.97.1
RUN mkdir /tmp/rust && cd /tmp/rust && curl -fsSLO "https://static.rust-lang.org/dist/rust-$RUST-x86_64-unknown-linux-gnu.tar.gz" \
    && curl -fsSLO "https://static.rust-lang.org/dist/rust-src-$RUST.tar.gz" \
    && echo "b4cdbc7cc6b0ee0a2666b1872769fdb2ad8393b28b63952f6493b4b400e4832b  rust-$RUST-x86_64-unknown-linux-gnu.tar.gz" | sha256sum -c - \
    && echo "59f02b4f23fd8d7193a3cb17ea192255ccf02f1109783d7988521334891d27ae  rust-src-$RUST.tar.gz" | sha256sum -c - \
    && tar xf "rust-$RUST-x86_64-unknown-linux-gnu.tar.gz" && tar xf "rust-src-$RUST.tar.gz" \
    && "./rust-$RUST-x86_64-unknown-linux-gnu/install.sh" --components=rustc,cargo,rust-std-x86_64-unknown-linux-gnu,rust-analyzer-preview --disable-ldconfig >/dev/null \
    && "./rust-src-$RUST/install.sh" --disable-ldconfig >/dev/null && ldconfig && cd / && rm -rf /tmp/rust \
    && cargo --version && rust-analyzer --version && test -f "$(rustc --print sysroot)/lib/rustlib/etc/lldb_lookup.py"
# Node, with the real TypeScript, Vitest, Jest and js-debug the js suite's
# last case takes its sample project through (tests/drive/js.py's
# test_the_real_ones finds them in /opt/blit-js): Node and js-debug by their
# SHA-256, the packages by their versions, with none of their scripts run.
ARG NODE=24.24.0
RUN cd /tmp && curl -fsSLO "https://nodejs.org/dist/v$NODE/node-v$NODE-linux-x64.tar.xz" \
    && echo "e18f625c59096773a08eabc889e41a9b44a265478ca3ad36441b66f8216dde17  node-v$NODE-linux-x64.tar.xz" | sha256sum -c \
    && tar -xJf "node-v$NODE-linux-x64.tar.xz" -C /usr/local --strip-components=1 --no-same-owner --exclude='*.md' --exclude=LICENSE \
    && rm "node-v$NODE-linux-x64.tar.xz" && node --version \
    && mkdir /opt/blit-js && cd /opt/blit-js \
    && npm install --prefix /opt/blit-js --ignore-scripts --no-fund --no-audit --save-exact \
       typescript@7.1.2 vitest@5.1.2 @vitest/coverage-v8@5.1.2 jest@30.5.2 >/dev/null \
    && curl -fsSL -o js-debug.tar.gz https://github.com/microsoft/vscode-js-debug/releases/download/v1.151.0/js-debug-dap-v1.151.0.tar.gz \
    && echo "e106f4b93e28240a6d02587709c9b243b866f0fa4a2db3fc44d6e7f69bef27d4  js-debug.tar.gz" | sha256sum -c \
    && tar -xzf js-debug.tar.gz --no-same-owner && rm js-debug.tar.gz && test -f js-debug/src/dapDebugServer.js && rm -rf /root/.npm
# (Git asks who is committing, and refuses a folder another user owns: the
# checkout is the runner's, mounted.)
RUN git config --system user.name blit-ci && git config --system user.email ci@blit.invalid \
    && git config --system --add safe.directory '*' && git config --system init.defaultBranch main
ENV LANG=C.UTF-8
# The tests run as the runner's user (1001), not root: a file made unreadable
# is then unreadable, as on a real machine.
RUN useradd -m -u 1001 ci 2>/dev/null || true
