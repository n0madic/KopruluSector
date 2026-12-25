# The product's Linux build and launch check (plan phase S, stage S6): tools/native/linux_app.sh. Mesa's lavapipe and the
# Vulkan validation layers run the SDL_GPU backend's check (stage S9: --gfx gpu --gfx-debug).
# SDL's Wayland driver needs libwayland-dev, libxkbcommon-dev and libdecor-0-dev (libdecor: the title bar where the
# compositor draws none, GNOME): SDL leaves out without a word a driver whose files it does not find, and loads the
# libraries as it runs, so the program needs none of them.
FROM ubuntu:25.10
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build pkg-config python3 \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev \
    libwayland-dev libxkbcommon-dev libdecor-0-dev \
    libgl-dev libegl-dev libgles-dev libpulse-dev libasound2-dev \
    xvfb xauth libgl1-mesa-dri mesa-utils \
    mesa-vulkan-drivers libvulkan1 vulkan-validationlayers \
 && rm -rf /var/lib/apt/lists/*
