// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#ifndef MESHTASTIC_FILTERS_H
#define MESHTASTIC_FILTERS_H

#include <stdbool.h>
#include "meshtastic/mqtt.pb-c.h"

enum filter_result {
	FILTER_PASS,
	FILTER_PORT,
	FILTER_POSITION,
	FILTER_MAP,
	FILTER_INVALID
};

enum psk_result {
	PSK_UNCHECKED,
	PSK_DEFAULT,
	PSK_UNKNOWN
};

struct precision_filter {
	bool enabled;
	unsigned min;
	unsigned max;
};

struct channel_key;
struct filters {
	char *channels;
	bool all_channels;
	struct channel_key *keys;
	size_t key_count;
	bool drop_invalid;
	bool port_enabled;
	bool ports[MESHTASTIC__PORT_NUM__MAX + 1];
	struct precision_filter position;
	struct precision_filter meshmap;
};

bool configure_ports(struct filters *filters, const char *list);
bool port_allowed(const struct filters *filters, const Meshtastic__Data *data);
bool position_allowed(const struct filters *filters, const Meshtastic__Data *data);
bool configure_public(struct filters *filters, const char *channels, const char *psks);
void clear_public(struct filters *filters);
bool valid_envelope(const Meshtastic__ServiceEnvelope *envelope);
enum filter_result filter_content(const struct filters *filters, const Meshtastic__ServiceEnvelope *envelope,
		const char *topic, enum psk_result *psk);

#endif
