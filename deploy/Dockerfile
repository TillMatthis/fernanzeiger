# Hub image. Build context is the repository root.
#   docker build -f deploy/Dockerfile .

FROM rust:1.83.0-bookworm AS build
WORKDIR /src
COPY hub/ ./
RUN cargo build --locked --release -p fernanzeiger-server

FROM debian:bookworm-slim
RUN apt-get update \
    && apt-get install -y --no-install-recommends ca-certificates \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /src/target/release/fernanzeiger-hub /usr/local/bin/fernanzeiger-hub
USER nobody
ENV FERNANZEIGER_BIND=0.0.0.0:8787
EXPOSE 8787
LABEL org.opencontainers.image.title="fernanzeiger-hub" \
      org.opencontainers.image.licenses="MIT"
CMD ["fernanzeiger-hub"]
