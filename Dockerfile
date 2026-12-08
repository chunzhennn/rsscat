# syntax=docker/dockerfile:1.7

# ------------------------------------------------------------------------------
# Stage 1: Build the React + Vite frontend (web/dist)
# ------------------------------------------------------------------------------
FROM node:24-slim AS web-builder

WORKDIR /src/web

RUN npm install -g pnpm@10

COPY web/package.json web/pnpm-lock.yaml ./
RUN --mount=type=cache,id=rsscat-pnpm-store,target=/root/.local/share/pnpm/store \
    pnpm install --frozen-lockfile

COPY web/ ./
RUN pnpm run build

# ------------------------------------------------------------------------------
# Stage 2: Build the C++26 rsscat backend (Ubuntu 26.04 ships GCC 16 & CMake 4)
# ------------------------------------------------------------------------------
FROM ubuntu:26.04 AS cpp-builder

ARG DEBIAN_FRONTEND=noninteractive
ARG APT_MIRROR=""

RUN if [ -n "$APT_MIRROR" ]; then \
      sed -i "s|http://archive.ubuntu.com/ubuntu|${APT_MIRROR}|g; s|http://security.ubuntu.com/ubuntu|${APT_MIRROR}|g" /etc/apt/sources.list.d/ubuntu.sources; \
    fi \
    && apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates \
      cmake \
      g++-16 \
      gcc-16 \
      git \
      libpcre2-dev \
      libspdlog-dev \
      libssl-dev \
      ninja-build \
      nlohmann-json3-dev \
      pkg-config \
      zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

COPY CMakeLists.txt CMakePresets.json ./
COPY librss/ ./librss/
COPY src/ ./src/

RUN --mount=type=cache,id=rsscat-fetchcontent,target=/var/cache/rsscat-deps \
    cmake -S . -B /build -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=gcc-16 \
      -DCMAKE_CXX_COMPILER=g++-16 \
      -DRSSCAT_BUILD_TESTS=OFF \
      -DFETCHCONTENT_BASE_DIR=/var/cache/rsscat-deps \
    && cmake --build /build --target rsscat -j"$(nproc)" \
    && strip /build/rsscat

# ------------------------------------------------------------------------------
# Stage 3: Minimal non-root runtime image (backend + static SPA)
# ------------------------------------------------------------------------------
FROM ubuntu:26.04 AS runtime

ARG DEBIAN_FRONTEND=noninteractive
ARG APT_MIRROR=""

LABEL org.opencontainers.image.title="rsscat" \
      org.opencontainers.image.description="Multi-tenant RSS blog monitor and group notification service with Xiaodouni web UI" \
      org.opencontainers.image.licenses="MIT"

RUN if [ -n "$APT_MIRROR" ]; then \
      sed -i "s|http://archive.ubuntu.com/ubuntu|${APT_MIRROR}|g; s|http://security.ubuntu.com/ubuntu|${APT_MIRROR}|g" /etc/apt/sources.list.d/ubuntu.sources; \
    fi \
    && apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates \
      curl \
      libpcre2-8-0 \
      libspdlog1.15 \
      libssl3t64 \
      libstdc++6 \
      tzdata \
      zlib1g \
    && rm -rf /var/lib/apt/lists/* \
    && groupadd --system --gid 10001 rsscat \
    && useradd --system --uid 10001 --gid 10001 --home-dir /app --shell /usr/sbin/nologin rsscat \
    && mkdir -p /app/web/dist /data /config \
    && chown -R rsscat:rsscat /app /data /config

WORKDIR /app

COPY --from=cpp-builder /build/rsscat /usr/local/bin/rsscat
COPY --from=web-builder /src/web/dist /app/web/dist
COPY config.example.toml /app/config.example.toml

ENV RSSCAT_CONFIG=/config/config.toml \
    RSSCAT_STATIC_DIR=/app/web/dist \
    TZ=Asia/Shanghai

EXPOSE 8080
VOLUME ["/data", "/config"]

USER 10001:10001

HEALTHCHECK --interval=30s --timeout=5s --start-period=10s --retries=3 \
  CMD curl -fsS "http://127.0.0.1:${RSSCAT_PORT:-8080}/healthz" || exit 1

ENTRYPOINT ["/usr/local/bin/rsscat"]
