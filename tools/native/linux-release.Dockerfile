# The Linux release's build (tools/release.sh linux; ADR 0029). The oldest glibc a release needs is the one of this
# image: Ubuntu 24.04's 2.39 (tools/release.sh checks it), so the program runs on that and every newer distribution; the
# dev image (linux.Dockerfile) is newer and must not build a release. Xvfb and Mesa's software GL run the check that the
# program starts.
FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build pkg-config nasm curl ca-certificates patch \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev \
    libgl-dev libegl-dev libgles-dev libpulse-dev libasound2-dev \
    xvfb xauth libgl1-mesa-dri \
 && rm -rf /var/lib/apt/lists/*
