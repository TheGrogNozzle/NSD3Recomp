# SPDX-License-Identifier: GPL-3.0-or-later
# A Linux build environment for NSD3Recomp (docs/LINUX.md): everything the `linux` preset,
# the decomp's bootstrap and the PS4 pack need, and nothing from the game. Build the
# program in it and the result runs on other Linux machines with glibc 2.38 or newer, the
# Steam Deck included (tools/linux/bundle.py prints what a build needs).
#
#   docker build --platform linux/amd64 -t nsd3recomp-linux tools/linux
#
# Mesa's software Vulkan driver (lavapipe) and Xvfb are included so that the program can
# be started inside the container, with no GPU, to check that it runs (docs/LINUX.md).
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        clang lld llvm libc++-18-dev libc++abi-18-dev \
        cmake ninja-build make git ca-certificates \
        python3 python3-numpy \
        libsdl2-dev libvulkan-dev glslang-tools spirv-tools \
        ffmpeg \
        mesa-vulkan-drivers xvfb xauth \
    && rm -rf /var/lib/apt/lists/*
