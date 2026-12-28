// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#ifndef MESHTASTIC_HOP_LIMIT_H
#define MESHTASTIC_HOP_LIMIT_H

#include <stddef.h>
#include <stdint.h>

enum hop_limit_result {
	HOP_LIMIT_UNCHANGED,
	HOP_LIMIT_MODIFIED,
	HOP_LIMIT_MALFORMED
};

enum hop_limit_result meshtastic_enforce_hop_limit(
		uint8_t *payload,
		size_t payload_length,
		uint8_t limit);

#endif
