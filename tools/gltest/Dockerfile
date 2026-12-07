# The KaiMods test image plus Mesa's software OpenGL ES, to check the GPU
# drawing backend (gfx_gl.c) against the CPU one on a PC:
#   docker build -t kaimods-gltest tools/gltest
#   docker run --rm -v "$PWD:/w" -w /w kaimods-gltest sh tools/gltest/run.sh
FROM kaimods-host
RUN apt-get update && apt-get install -y --no-install-recommends \
        libegl-dev libgles-dev libegl-mesa0 libgl1-mesa-dri python3-pil \
    && rm -rf /var/lib/apt/lists/*
