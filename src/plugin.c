// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

#include <mosquitto.h>
#include <mosquitto_plugin.h>

#include "hop_limit.h"
#include "filters.h"

mosq_plugin_EXPORT int mosquitto_plugin_version(
		int supported_version_count,
		const int *supported_versions)
{
	if(supported_versions == NULL || supported_version_count < 1){
		return -1;
	}

	for(int i = 0; i < supported_version_count; i++){
		if(supported_versions[i] == MOSQ_PLUGIN_VERSION){
			return MOSQ_PLUGIN_VERSION;
		}
	}

	return -1;
}

struct counter {
	uint64_t value;
	uint64_t published;
	bool initialized;
};

struct plugin_config {
	unsigned stats_interval;
	time_t next_update;
	struct counter messages;
	struct counter filtered;
	struct counter port_filtered;
	struct counter position_filtered;
	struct counter map_filtered;
	struct counter psk_default;
	struct counter psk_unknown;
	struct counter bytes;
	struct counter modified;
	struct counter malformed;
	size_t root_length;
	struct filters filters;
	bool hops_enabled;
	uint8_t hops_max;
	char root[];
};

static void publish_counter(const char *topic, struct counter *counter)
{
	if(counter->initialized && counter->published == counter->value){
		return;
	}

	char payload[32];
	int length = snprintf(payload, sizeof(payload), "%" PRIu64, counter->value);
	int rc = mosquitto_broker_publish_copy(NULL, topic, length, payload, 0, true, NULL);
	if(rc == MOSQ_ERR_SUCCESS){
		counter->published = counter->value;
		counter->initialized = true;
	}else{
		mosquitto_log_printf(MOSQ_LOG_WARNING, "msh-plugin: publishing %s failed (%d)", topic, rc);
	}
}

static int handle_tick(int event, void *event_data, void *userdata)
{
	struct plugin_config *config = userdata;
	struct timespec now;
	(void)event;
	(void)event_data;

	/* Mosquitto 2.0.22 leaves the tick timestamp unset. */
	if(clock_gettime(CLOCK_MONOTONIC, &now) != 0 || now.tv_sec < config->next_update){
		return MOSQ_ERR_SUCCESS;
	}
	config->next_update = now.tv_sec + config->stats_interval;

	publish_counter("$SYS/meshtastic/messages/received", &config->messages);
	publish_counter("$SYS/meshtastic/messages/filtered", &config->filtered);
	publish_counter("$SYS/meshtastic/filtered/portnum", &config->port_filtered);
	publish_counter("$SYS/meshtastic/filtered/position_precision", &config->position_filtered);
	publish_counter("$SYS/meshtastic/filtered/map_precision", &config->map_filtered);
	publish_counter("$SYS/meshtastic/psk/default", &config->psk_default);
	publish_counter("$SYS/meshtastic/psk/unknown", &config->psk_unknown);
	publish_counter("$SYS/meshtastic/bytes/received", &config->bytes);
	publish_counter("$SYS/meshtastic/hop_limit/modified", &config->modified);
	publish_counter("$SYS/meshtastic/hop_limit/malformed", &config->malformed);
	return MOSQ_ERR_SUCCESS;
}

static int handle_message(int event, void *event_data, void *userdata)
{
	struct mosquitto_evt_message *message = event_data;

	(void)event;
	struct plugin_config *config = userdata;

	if(message == NULL || message->topic == NULL){
		return 0;
	}

	const size_t len = config->root_length;
	if(strncmp(message->topic, config->root, len) != 0
			|| (message->topic[len] != '\0' && message->topic[len] != '/')){
		return 0;
	}

	config->messages.value++;
	config->bytes.value += message->payloadlen;
	Meshtastic__ServiceEnvelope *envelope = NULL;
	enum filter_result decision = FILTER_INVALID;
	if(!message->payloadlen || !message->payload){
		goto done;
	}

	envelope = meshtastic__service_envelope__unpack(NULL, message->payloadlen, message->payload);
	if(!valid_envelope(envelope)){
		config->malformed.value++;
		goto done;
	}

	if(config->hops_enabled){
		enum hop_limit_result result = meshtastic_enforce_hop_limit(
				message->payload, message->payloadlen, config->hops_max);
		if(result == HOP_LIMIT_MALFORMED){
			config->malformed.value++;
			goto done;
		}
		if(result == HOP_LIMIT_MODIFIED){
			config->modified.value++;
			mosquitto_log_printf(MOSQ_LOG_INFO, "msh-plugin: set hop_limit to %d on %s",
					config->hops_max, message->topic);
		}
	}

	enum psk_result psk;
	decision = filter_content(&config->filters, envelope, message->topic, &psk);
	if(psk == PSK_DEFAULT){
		config->psk_default.value++;
	}else if(psk == PSK_UNKNOWN){
		config->psk_unknown.value++;
	}
done:
	meshtastic__service_envelope__free_unpacked(envelope, NULL);
	switch(decision){
		case FILTER_PASS:
			return MOSQ_ERR_SUCCESS;
		case FILTER_PORT:
			config->port_filtered.value++;
			break;
		case FILTER_POSITION:
			config->position_filtered.value++;
			break;
		case FILTER_MAP:
			config->map_filtered.value++;
			break;
		case FILTER_INVALID:
			break;
	}
	config->filtered.value++;
	return MOSQ_ERR_ACL_DENIED;
}

static bool parse_uint(const char *text, unsigned max, unsigned *out)
{
	if(!text || !*text || text[strspn(text, "0123456789")]){
		return false;
	}
	unsigned long n = strtoul(text, NULL, 10);
	if(n > max){
		return false;
	}
	*out = (unsigned)n;
	return true;
}

static bool parse_bool(const char *text, bool *out)
{
	if(text && !strcmp(text, "true")){
		*out = true;
	}else if(text && !strcmp(text, "false")){
		*out = false;
	}else{
		return false;
	}
	return true;
}

static const char *feature_status(bool enabled)
{
	return enabled ? "enabled" : "not enabled";
}

static void log_features(const struct plugin_config *config)
{
	const struct filters *filters = &config->filters;
	mosquitto_log_printf(MOSQ_LOG_INFO, "msh-plugin features for %s/#", config->root);
	mosquitto_log_printf(MOSQ_LOG_INFO, " ├── Hop limit enforcement %s.", feature_status(config->hops_enabled));
	mosquitto_log_printf(MOSQ_LOG_INFO, " ├── Dropping invalid public channel messages %s.", feature_status(filters->drop_invalid));
	mosquitto_log_printf(MOSQ_LOG_INFO, " ├── Port filtering %s.", feature_status(filters->port_enabled));
	mosquitto_log_printf(MOSQ_LOG_INFO, " ├── Position precision filtering %s.", feature_status(filters->position.enabled));
	mosquitto_log_printf(MOSQ_LOG_INFO, " ├── Mesh map precision filtering %s.", feature_status(filters->meshmap.enabled));
	mosquitto_log_printf(MOSQ_LOG_INFO, " └── $SYS statistics %s.", feature_status(config->stats_interval != 0));
}

static void free_config(struct plugin_config *config)
{
	if(config){
		clear_public(&config->filters);
		free(config);
	}
}

mosq_plugin_EXPORT int mosquitto_plugin_init(
		mosquitto_plugin_id_t *identifier,
		void **userdata,
		struct mosquitto_opt *options,
		int option_count)
{
	bool hops_enabled = false;
	unsigned hops_max = 0;
	unsigned stats_interval = 10;
	const char *channels = "LongFast,ShortFast,EdgeFastLow";
	const char *psks = "AQ==,WQ==";
	const char *ports = "1,3,4,5,7,67,73";
	const char *root = "msh";
	struct filters filters = {
		.port_enabled = false,
		.position = {.enabled = true, .min = 10, .max = 16},
		.meshmap = {.enabled = true, .min = 10, .max = 16}
	};
	*userdata = NULL;

	for(int i = 0; i < option_count; i++){
		const char *key = options[i].key;
		const char *value = options[i].value;
		if(strncmp(key, "meshtastic_", strlen("meshtastic_")) == 0){
			key += strlen("meshtastic_");
		}
		bool valid = true;
		if(!value || !*value){
			valid = false;
		}else if(!strcmp(key, "root_topic")){
			root = value;
		}else if(!strcmp(options[i].key, "msh_stats_interval")){
			valid = parse_uint(value, 86400, &stats_interval);
		}else if(!strcmp(key, "hops_enabled")){
			valid = parse_bool(value, &hops_enabled);
		}else if(!strcmp(key, "hops_maxhops")){
			valid = parse_uint(value, 7, &hops_max);
		}else if(!strcmp(key, "public_channels")){
			channels = value;
		}else if(!strcmp(key, "public_psks")){
			psks = value;
		}else if(!strcmp(key, "public_drop_invalid")){
			valid = parse_bool(value, &filters.drop_invalid);
		}else if(!strcmp(key, "portfilter_enabled")){
			valid = parse_bool(value, &filters.port_enabled);
		}else if(!strcmp(key, "portfilter_ports")){
			ports = value;
		}else if(!strcmp(key, "positionfilter_enabled")){
			valid = parse_bool(value, &filters.position.enabled);
		}else if(!strcmp(key, "positionfilter_precision_min")){
			valid = parse_uint(value, 32, &filters.position.min);
		}else if(!strcmp(key, "positionfilter_precision_max")){
			valid = parse_uint(value, 32, &filters.position.max);
		}else if(!strcmp(key, "meshmapfilter_enabled")){
			valid = parse_bool(value, &filters.meshmap.enabled);
		}else if(!strcmp(key, "meshmapfilter_precision_min")){
			valid = parse_uint(value, 32, &filters.meshmap.min);
		}else if(!strcmp(key, "meshmapfilter_precision_max")){
			valid = parse_uint(value, 32, &filters.meshmap.max);
		}
		if(!valid){
			mosquitto_log_printf(MOSQ_LOG_ERR, "msh-plugin: invalid value for %s", key);
			return MOSQ_ERR_INVAL;
		}
	}
	if(filters.meshmap.min > filters.meshmap.max){
		mosquitto_log_printf(MOSQ_LOG_ERR, "msh-plugin: meshmapfilter_precision_min exceeds meshmapfilter_precision_max");
		return MOSQ_ERR_INVAL;
	}
	if(filters.position.min > filters.position.max || !configure_ports(&filters, ports)){
		mosquitto_log_printf(MOSQ_LOG_ERR, "msh-plugin: invalid precision range or port list");
		return MOSQ_ERR_INVAL;
	}

	/* Accept both a literal root and its MQTT subtree filter. */
	size_t root_length = root ? strlen(root) : 0;
	if(root_length >= 2 && strcmp(root + root_length - 2, "/#") == 0){
		root_length -= 2;
	}
	if(!root_length || strcspn(root, "+#") < root_length){
		mosquitto_log_printf(MOSQ_LOG_ERR, "msh-plugin: expected a nonempty root topic with optional /#");
		return MOSQ_ERR_INVAL;
	}

	struct plugin_config *config = calloc(1, sizeof(*config) + root_length + 1);
	if(!config){
		return MOSQ_ERR_NOMEM;
	}
	config->hops_enabled = hops_enabled;
	config->hops_max = hops_max;
	config->stats_interval = stats_interval;
	config->filters = filters;
	if(!configure_public(&config->filters, channels, psks)){
		mosquitto_log_printf(MOSQ_LOG_ERR, "msh-plugin: invalid public channel list or PSK configuration");
		free_config(config);
		return MOSQ_ERR_INVAL;
	}
	if(config->filters.all_channels && config->filters.drop_invalid){
		mosquitto_log_printf(MOSQ_LOG_WARNING,
				"msh-plugin: plugin_opt_meshtastic_public_channels includes '*' and "
				"plugin_opt_meshtastic_public_drop_invalid is true. "
				"Private channel messages that cannot be decrypted with the configured public PSKs "
				"will be dropped. List public channels explicitly to preserve private traffic.");
	}
	config->root_length = root_length;
	memcpy(config->root, root, root_length);
	config->root[root_length] = '\0';
	int rc = mosquitto_callback_register(
			identifier,
			MOSQ_EVT_MESSAGE,
			handle_message,
			NULL,
			config);
	if(rc == MOSQ_ERR_SUCCESS && stats_interval){
		rc = mosquitto_callback_register(identifier, MOSQ_EVT_TICK, handle_tick, NULL, config);
		if(rc != MOSQ_ERR_SUCCESS){
			mosquitto_callback_unregister(identifier, MOSQ_EVT_MESSAGE, handle_message, NULL);
		}
	}
	if(rc == MOSQ_ERR_SUCCESS){
		*userdata = config;
		log_features(config);
	}else{
		free_config(config);
	}
	return rc;
}

mosq_plugin_EXPORT int mosquitto_plugin_cleanup(
		void *userdata,
		struct mosquitto_opt *options,
		int option_count)
{
	free_config(userdata);
	(void)options;
	(void)option_count;

	return 0;
}
