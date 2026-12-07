# Host tests and UI previews for KaiMods (no devkit needed):
#   docker build -t kaimods-host tests
#   docker run --rm -v "$PWD:/w" -w /w/tests kaimods-host make
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
      gcc make libc6-dev python3 libarchive-dev zlib1g-dev p7zip-full zip libmbedtls-dev libwebp-dev ca-certificates \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /w
