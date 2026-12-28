// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#include "hop_limit.h"
#include "meshtastic/mqtt.pb-c.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) \
	do{ \
		if(!(condition)){ \
			fprintf(stderr, "check failed at %s:%d: %s\n", \
					__FILE__, __LINE__, #condition); \
			exit(EXIT_FAILURE); \
		} \
	}while(0)

static void test_service_envelope_hop_limit_is_zeroed(void)
{
	uint8_t payload[] = {
		0x0A, 0x02, 0x48, 0x03,
		0x12, 0x08, 'L', 'o', 'n', 'g', 'F', 'a', 's', 't'
	};

	CHECK(meshtastic_enforce_hop_limit(
			payload,
			sizeof(payload),
			0) == HOP_LIMIT_MODIFIED);
	CHECK(payload[3] == 0);

	/* A zero hop_limit can be omitted from the wire entirely. */
	uint8_t start_only[] = {0x0A, 0x02, 0x78, 0x07};
	CHECK(meshtastic_enforce_hop_limit(start_only, sizeof(start_only), 0) == HOP_LIMIT_MODIFIED);
	CHECK(start_only[3] == 0);
	CHECK(meshtastic_enforce_hop_limit(start_only, sizeof(start_only), 0) == HOP_LIMIT_UNCHANGED);
}

static void test_multibyte_hop_limit(void)
{
	uint8_t payload[] = {0x0A, 0x03, 0x48, 0x82, 0x01};
	CHECK(meshtastic_enforce_hop_limit(payload, sizeof(payload), 2) == HOP_LIMIT_MODIFIED);
	CHECK(payload[3] == 0x82 && payload[4] == 0);
	CHECK(meshtastic_enforce_hop_limit(payload, sizeof(payload), 3) == HOP_LIMIT_UNCHANGED);
}

static void test_malformed_packet_does_not_partially_change_envelope(void)
{
	uint8_t payload[] = {
		0x0A, 0x02, 0x48, 0x03,
		0x12, 0x08, 'L', 'o', 'n', 'g', 'F', 'a', 's', 't',
		0x0A, 0x01, 0x48
	};

	CHECK(meshtastic_enforce_hop_limit(
			payload,
			sizeof(payload),
			0) == HOP_LIMIT_MALFORMED);
	CHECK(payload[3] == 3);
}

static void test_zero_limit_packet_is_unchanged(void)
{
	uint8_t payload[] = {
		0x0A, 0x02, 0x48, 0x00,
		0x12, 0x08, 'L', 'o', 'n', 'g', 'F', 'a', 's', 't'
	};

	CHECK(meshtastic_enforce_hop_limit(
			payload,
			sizeof(payload),
			0) == HOP_LIMIT_UNCHANGED);
	CHECK(payload[3] == 0);
}

static void test_generated_bindings(void)
{
	Meshtastic__MeshPacket packet = MESHTASTIC__MESH_PACKET__INIT;
	Meshtastic__ServiceEnvelope envelope = MESHTASTIC__SERVICE_ENVELOPE__INIT;
	uint8_t payload[128];
	packet.hop_limit = 5;
	envelope.packet = &packet;
	envelope.channel_id = "Test";
	CHECK(meshtastic__service_envelope__get_packed_size(&envelope) <= sizeof(payload));
	size_t len = meshtastic__service_envelope__pack(&envelope, payload);
	CHECK(meshtastic_enforce_hop_limit(payload, len, 2) == HOP_LIMIT_MODIFIED);
	Meshtastic__ServiceEnvelope *decoded =
			meshtastic__service_envelope__unpack(NULL, len, payload);
	CHECK(decoded && decoded->packet && decoded->packet->hop_limit == 2);
	meshtastic__service_envelope__free_unpacked(decoded, NULL);

	/* An explicit zero latitude must remain distinguishable from an absent field. */
	const uint8_t equator[] = {0x0d, 0, 0, 0, 0};
	Meshtastic__Position *position = meshtastic__position__unpack(NULL, sizeof(equator), equator);
	CHECK(position && position->latitude_i == 0);
	CHECK(meshtastic__position__get_packed_size(position) == sizeof(equator));
	meshtastic__position__free_unpacked(position, NULL);
}

int main(void)
{
	uint8_t direct[] = {0x0A, 0x04, 0x48, 7, 0x78, 7};
	CHECK(meshtastic_enforce_hop_limit(direct, sizeof(direct), 1) == HOP_LIMIT_MODIFIED);
	CHECK(direct[3] == 1 && direct[5] == 1);
	CHECK(meshtastic_enforce_hop_limit(direct, sizeof(direct), 1) == HOP_LIMIT_UNCHANGED);

	uint8_t relayed[] = {0x0A, 0x04, 0x78, 7, 0x48, 5};
	CHECK(meshtastic_enforce_hop_limit(relayed, sizeof(relayed), 1) == HOP_LIMIT_MODIFIED);
	CHECK(relayed[3] == 3 && relayed[5] == 1);

	test_generated_bindings();
	test_service_envelope_hop_limit_is_zeroed();
	test_multibyte_hop_limit();
	test_malformed_packet_does_not_partially_change_envelope();
	test_zero_limit_packet_is_unchanged();
	return 0;
}
