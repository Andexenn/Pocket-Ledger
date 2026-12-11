FROM ubuntu:24.04 AS build

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        cmake \
        g++ \
        make \
        libdrogon-dev \
        libjsoncpp-dev \
        uuid-dev \
        zlib1g-dev \
        libssl-dev \
        libpq-dev \
        libsqlite3-dev \
        libmariadb-dev \
        libbrotli-dev \
        libhiredis-dev \
        libyaml-cpp-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . .
RUN cmake -S . -B /build \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_HTTP=ON \
        -DBUILD_NET=OFF \
        -DBUILD_SQLITE=OFF \
        -DBUILD_TESTS=OFF \
        -DBUILD_BENCH=OFF \
    && cmake --build /build --parallel "$(nproc)"

FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        libdrogon1t64 \
        ca-certificates \
        curl \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=build /build/pocketledger_app /app/pocketledger_app
COPY --from=build /build/config.json /app/config.json
RUN sed -i 's/"127.0.0.1"/"0.0.0.0"/' /app/config.json

EXPOSE 8848
HEALTHCHECK --interval=5s --timeout=2s --retries=12 \
    CMD curl -fsS http://127.0.0.1:8848/api/health || exit 1

CMD ["/app/pocketledger_app", "/app/config.json"]
