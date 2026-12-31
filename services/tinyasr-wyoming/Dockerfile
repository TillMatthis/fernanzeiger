# tinyasr-wyoming image. Build context is this directory:
#   docker build -f services/tinyasr-wyoming/Dockerfile services/tinyasr-wyoming
#
# GPL-3.0-or-later program (see LICENSE here), separate from the proprietary
# hub; the two talk only Wyoming TCP. tinyasr needs Rust >= 1.89 (AVX-512
# intrinsics), so the build image is newer than the hub's rust:1.88.0.
FROM rust:1.89.0-bookworm AS build
WORKDIR /src
COPY Cargo.toml Cargo.lock ./
COPY src/ ./src/
RUN cargo build --locked --release

FROM debian:bookworm-slim
# Pure Rust (tinyasr has no FFI); no extra runtime libraries needed.
COPY --from=build /src/target/release/tinyasr-wyoming /usr/local/bin/tinyasr-wyoming
USER nobody
# Model dir is mounted read-only at runtime (see deploy/compose.yaml).
ENV TINYASR_BIND=127.0.0.1:10301
EXPOSE 10301
LABEL org.opencontainers.image.title="tinyasr-wyoming" \
      org.opencontainers.image.licenses="GPL-3.0-or-later"
# TINYASR_MODEL (and optionally TINYASR_VAD) must be set at runtime.
CMD ["tinyasr-wyoming"]
