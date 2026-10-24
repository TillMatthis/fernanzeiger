# Hub image. Build context is the repository root.
#   docker build -f deploy/Dockerfile .

# The hub embeds protocol/profiles/ when it compiles, so protocol/ sits beside hub/.
FROM rust:1.88.0-bookworm AS build
WORKDIR /src
COPY hub/ ./hub/
COPY protocol/ ./protocol/
WORKDIR /src/hub
RUN cargo build --locked --release -p fernanzeiger-server

FROM debian:bookworm-slim
RUN apt-get update \
    && apt-get install -y --no-install-recommends ca-certificates \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /src/hub/target/release/fernanzeiger-hub /usr/local/bin/fernanzeiger-hub
USER nobody
ENV FERNANZEIGER_BIND=0.0.0.0:8787
EXPOSE 8787
LABEL org.opencontainers.image.title="fernanzeiger-hub" \
      org.opencontainers.image.licenses="LicenseRef-PolyForm-Noncommercial-1.0.0"
CMD ["fernanzeiger-hub"]
