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
# picks on a machine that has one.
FROM gcc:16 AS gcc

FROM ubuntu:26.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake ninja-build pkg-config ccache git ca-certificates curl file xxd make procps less bsdextrautils locales tzdata \
      libsdl3-dev libfreetype-dev libfontconfig-dev zlib1g-dev libvulkan-dev mesa-vulkan-drivers vulkan-tools \
      libpng-dev libturbojpeg0-dev libgif-dev libwebp-dev librsvg2-dev libcairo2-dev libpoppler-glib-dev \
      fonts-dejavu-core xvfb \
      python3 python3-venv python3-pip python3-pytest python3-coverage python3-numpy python3-h5py python3-openpyxl \
      python3-tqdm python3-matplotlib python3-debugpy \
      gdb gdb-multiarch gcc-arm-none-eabi libnewlib-arm-none-eabi binutils-arm-none-eabi \
      gcc-riscv64-unknown-elf qemu-system-arm qemu-system-misc qemu-utils \
      iverilog verilator yosys tcl ngspice \
      rsync \
      clang lld llvm lldb libclang-rt-dev zsh poppler-utils cvise \
    && rm -rf /var/lib/apt/lists/* \
    && sed -i 's/^# *en_US.UTF-8/en_US.UTF-8/' /etc/locale.gen && locale-gen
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
# (Git asks who is committing, and refuses a folder another user owns: the
# checkout is the runner's, mounted.)
RUN git config --system user.name blit-ci && git config --system user.email ci@blit.invalid \
    && git config --system --add safe.directory '*' && git config --system init.defaultBranch main
ENV LANG=C.UTF-8
# The tests run as the runner's user (1001), not root: a file made unreadable
# is then unreadable, as on a real machine.
RUN useradd -m -u 1001 ci 2>/dev/null || true
