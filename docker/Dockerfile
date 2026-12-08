FROM ubuntu:24.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake ninja-build pkg-config libpqxx-dev libsodium-dev libssl-dev libspdlog-dev nlohmann-json3-dev libgtest-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
ARG BUILD_JOBS=1
RUN cmake -S . -B build -G Ninja -DBUILD_CLIENT=OFF && cmake --build build --parallel ${BUILD_JOBS} && ctest --test-dir build --output-on-failure
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends libpqxx-7.8t64 libsodium23 libssl3t64 libspdlog1.12 && rm -rf /var/lib/apt/lists/* && useradd -r -u 10001 app
COPY --from=build /src/build/server/ldm-server /src/build/server/ldm-backup-worker /app/
USER app
EXPOSE 7443
ENTRYPOINT ["/app/ldm-server"]
