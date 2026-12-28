FROM eclipse-mosquitto:latest AS builder
USER root
RUN apk add --no-cache build-base cmake openssl-dev cjson-dev protobuf-c-dev protobuf-c-compiler \
    protoc protobuf-dev py3-protobuf openssl py3-cryptography py3-paho-mqtt

# The official image omits headers. Extract only those for the running broker version.
RUN version="$(mosquitto -h | awk '/^mosquitto version / {print $3; exit}')" \
    && test -n "$version" \
    && wget -O /tmp/broker.tar.gz "https://mosquitto.org/files/source/mosquitto-$version.tar.gz" \
    && tar -xzf /tmp/broker.tar.gz -C /tmp "mosquitto-$version/include" \
    && mv "/tmp/mosquitto-$version/include" /broker-headers

WORKDIR /plugin
COPY CMakeLists.txt .
COPY cmake/ cmake/
COPY protobufs/meshtastic/ protobufs/meshtastic/
COPY src/ src/
COPY tests/ tests/
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DMOSQUITTO_INCLUDE_DIR=/broker-headers \
    && cmake --build build --parallel 4 \
    && ctest --test-dir build --output-on-failure \
    && cmake --install build --prefix /usr/local

RUN mkdir -p /mosquitto/certs && chown mosquitto:mosquitto /mosquitto/certs
USER mosquitto
RUN --network=none python3 -u tests/integration.py

FROM scratch AS artifact
COPY --from=builder /usr/local/lib/libmosquitto_msh_plugin.so /
