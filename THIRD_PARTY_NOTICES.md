# Third-party notices

The [project license](LICENSE) covers this repository's original work.
The following components have their own licenses. For dependencies installed
locally or during a Docker build, consult the notices supplied with the
version you use.

## Schemas and generated code

- **[Meshtastic® protobufs](https://github.com/meshtastic/protobufs)** supply
  the MQTT schema and its imports through the [protobufs submodule](protobufs).
  After initializing the submodule, see `protobufs/LICENSE` for the GNU GPL
  version 3 license included with the checked-out revision.
- **Protocol Buffers** supplies `protoc`, the Python descriptor tools and
  `google/protobuf/descriptor.proto`. Copyright 2008 Google Inc. All rights
  reserved. [BSD-3-Clause](https://github.com/protocolbuffers/protobuf/blob/main/LICENSE).
- **protobuf-c** supplies the `protoc-c` generator and the `libprotobuf-c`
  runtime linked by the plugin. Copyright (c) 2008–2022, Dave Benson and the
  protobuf-c authors. All rights reserved.
  [BSD-2-Clause for version 1.4.1](https://github.com/protobuf-c/protobuf-c/blob/v1.4.1/LICENSE).

CMake generates C bindings for the Meshtastic schemas and the Protocol
Buffers descriptor schema in the build directory and compiles them into
the plugin. The generated files are excluded from version control.

## Broker and cryptography

- **Eclipse® Mosquitto™** supplies the broker and plugin API headers.
  The [project licenses](https://projects.eclipse.org/projects/iot.mosquitto)
  are the Eclipse Public License 2.0 and Eclipse Distribution License 1.0
  (BSD-3-Clause), offered as alternatives.
- **OpenSSL** supplies AES-CTR through `libcrypto`. OpenSSL 3.x uses the
  [Apache License 2.0](https://openssl-library.org/source/license/).

## Integration tests

- **Eclipse® Paho™ MQTT Python client** drives MQTT test connections.
  The [version 1.6.1 source notice](https://github.com/eclipse-paho/paho.mqtt.python/blob/v1.6.1/src/paho/mqtt/client.py)
  lists the Eclipse Public License 2.0 and Eclipse Distribution License 1.0.
- **Python cryptography** encrypts test packets. It is available under
  [Apache-2.0 or BSD-3-Clause](https://github.com/pyca/cryptography/blob/main/LICENSE).

## Trademarks

Eclipse®, Mosquitto™ and Paho™ are trademarks of Eclipse Foundation AISBL.
Meshtastic® is a registered trademark of Meshtastic LLC.
This site is not affiliated with or endorsed by the Meshtastic project.
