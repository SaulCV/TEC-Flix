# syntax=docker/dockerfile:1
# Imagen única para los servicios C++ de Tecflix.
# Etapa 1: compila. Etapa 2: solo lo necesario para ejecutar.

FROM ubuntu:24.04 AS build
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake git curl zip unzip tar pkg-config ninja-build \
        ca-certificates python3 libssl-dev libsasl2-dev zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

ENV VCPKG_ROOT=/opt/vcpkg
RUN git clone --depth 1 https://github.com/microsoft/vcpkg.git $VCPKG_ROOT \
    && $VCPKG_ROOT/bootstrap-vcpkg.sh -disableMetrics

WORKDIR /src
COPY . .

# Las cachés hacen que solo la primera compilación sea lenta
RUN --mount=type=cache,target=/root/.cache/vcpkg \
    --mount=type=cache,target=/src/build \
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake \
    && cmake --build build --target users-api metadata-api streaming-api \
    && mkdir -p /out/bin /out/lib \
    && cp build/users-api/users-api build/metadata-api/metadata-api build/streaming-api/streaming-api /out/bin/ \
    && for b in /out/bin/*; do \
         ldd "$b" | awk '/=> \// {print $3}' | grep -vE '^/(usr/)?lib' | xargs -r -I{} cp -L {} /out/lib/; \
       done

FROM ubuntu:24.04 AS runtime
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        libssl3t64 libsasl2-2 zlib1g ca-certificates curl ffmpeg \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /out/bin/ /app/bin/
COPY --from=build /out/lib/ /app/lib/
ENV LD_LIBRARY_PATH=/app/lib
WORKDIR /data
