# SPDX-License-Identifier: GPL-3.0-only
"""Expose proto3 optional fields as explicit oneofs for protobuf-c 1.4."""

import sys
from pathlib import Path

from google.protobuf.descriptor_pb2 import FileDescriptorSet


def prepare(message):
    for field in message.field:
        if field.proto3_optional:
            # protoc already created a single-field oneof for presence.
            # Keep its index, but avoid a C name collision with the field.
            oneof = message.oneof_decl[field.oneof_index]
            oneof.name = "optional_" + field.name
            field.ClearField("proto3_optional")
    for nested in message.nested_type:
        prepare(nested)


path = Path(sys.argv[1])
schemas = FileDescriptorSet.FromString(path.read_bytes())
for schema in schemas.file:
    for message in schema.message_type:
        prepare(message)
path.write_bytes(schemas.SerializeToString())
