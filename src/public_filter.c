// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#define _POSIX_C_SOURCE 200809L
#include "filters.h"

#include <limits.h>
#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>

struct channel_key {
	uint8_t bytes[32];
	const EVP_CIPHER *cipher;
};

static bool parse_key(struct channel_key *key, const char *encoded)
{
	static const uint8_t default_key[16] = {
		0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
		0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01
	};
	size_t len = strlen(encoded);
	if(len != 4 && len != 24 && len != 44){
		return false;
	}
	uint8_t decoded[33], canonical[45];
	int n = EVP_DecodeBlock(decoded, (const unsigned char *)encoded, (int)len);
	if(n < 3){
		return false;
	}
	n -= (encoded[len-1] == '=') + (encoded[len-2] == '=');
	if(EVP_EncodeBlock(canonical, decoded, n) != (int)len || memcmp(encoded, canonical, len)){
		return false;
	}
	if(n == 1 && decoded[0] != 0){
		/* Meshtastic expands one-byte indexes by incrementing the last key byte. */
		memcpy(key->bytes, default_key, sizeof(default_key));
		key->bytes[15] += decoded[0] - 1;
		n = 16;
	}else if(n == 16 || n == 32){
		memcpy(key->bytes, decoded, n);
	}else{
		return false;
	}
	key->cipher = n == 16 ? EVP_aes_128_ctr() : EVP_aes_256_ctr();
	return true;
}

static char *trim(char *value)
{
	value += strspn(value, " \t");
	size_t n = strlen(value);
	while(n && (value[n-1] == ' ' || value[n-1] == '\t')){
		value[--n] = '\0';
	}
	return value;
}

bool configure_public(struct filters *filters, const char *channels, const char *psks)
{
	/* Store trimmed channel names as consecutive NUL-terminated strings. */
	filters->channels = calloc(strlen(channels) + 2, 1);
	if(!filters->channels){
		return false;
	}
	char *dest = filters->channels;
	char *list = strdup(channels);
	if(!list){
		return false;
	}
	char *save;
	for(char *item = strtok_r(list, ",", &save); item; item = strtok_r(NULL, ",", &save)){
		char *name = trim(item);
		if(strcmp(name, "*") == 0){
			filters->all_channels = true;
		}
		if(*name){
			strcpy(dest, name);
			dest += strlen(name) + 1;
		}
	}
	free(list);
	if(!*filters->channels){
		return false;
	}

	list = strdup(psks);
	if(!list){
		return false;
	}
	size_t count = 1;
	for(const char *p = psks; *p; p++){
		count += *p == ',';
	}
	filters->keys = calloc(count, sizeof(*filters->keys));
	if(filters->keys){
		for(char *item = strtok_r(list, ",", &save); item; item = strtok_r(NULL, ",", &save)){
			if(!parse_key(&filters->keys[filters->key_count], trim(item))){
				break;
			}
			filters->key_count++;
		}
	}
	free(list);
	return filters->key_count == count;
}

void clear_public(struct filters *filters)
{
	free(filters->channels);
	if(filters->keys){
		OPENSSL_cleanse(filters->keys, filters->key_count * sizeof(*filters->keys));
		free(filters->keys);
	}
}

static bool valid_data(const Meshtastic__Data *data)
{
	return data && data->portnum > 0 && data->portnum <= MESHTASTIC__PORT_NUM__MAX;
}

static enum filter_result filter_data(const struct filters *filters, const Meshtastic__Data *data, bool public_channel)
{
	if(!public_channel && data->portnum != MESHTASTIC__PORT_NUM__MAP_REPORT_APP){
		return FILTER_PASS;
	}
	if(public_channel && !port_allowed(filters, data)){
		return FILTER_PORT;
	}
	if(!position_allowed(filters, data)){
		return data->portnum == MESHTASTIC__PORT_NUM__MAP_REPORT_APP ? FILTER_MAP : FILTER_POSITION;
	}
	return FILTER_PASS;
}

bool valid_envelope(const Meshtastic__ServiceEnvelope *envelope)
{
	if(!envelope || !envelope->packet || !*envelope->channel_id){
		return false;
	}
	const Meshtastic__MeshPacket *packet = envelope->packet;
	switch(packet->payload_variant_case){
		case MESHTASTIC__MESH_PACKET__PAYLOAD_VARIANT_DECODED:
			return valid_data(packet->decoded);
		case MESHTASTIC__MESH_PACKET__PAYLOAD_VARIANT_ENCRYPTED:
			return packet->encrypted.len != 0;
		default:
			return false;
	}
}

static void put_le32(uint8_t *dest, uint32_t value)
{
	for(unsigned i = 0; i < 4; i++){
		dest[i] = (uint8_t)(value >> (8 * i));
	}
}

static enum filter_result check_encrypted(const struct filters *filters, const Meshtastic__MeshPacket *packet,
		bool public_channel, enum psk_result *psk)
{
	enum filter_result fallback = public_channel && filters->drop_invalid ? FILTER_INVALID : FILTER_PASS;
	if(packet->pki_encrypted || packet->encrypted.len > INT_MAX - EVP_MAX_BLOCK_LENGTH){
		return fallback;
	}

	uint8_t nonce[16] = {0};
	put_le32(nonce, packet->id);
	put_le32(nonce + 8, packet->from);
	EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
	uint8_t *plain = OPENSSL_malloc(packet->encrypted.len + EVP_MAX_BLOCK_LENGTH);
	enum filter_result result = FILTER_INVALID;
	if(!ctx || !plain){
		goto done;
	}

	/* CTR has no authentication tag. Require a recognizable Data message. */
	result = fallback;
	*psk = PSK_UNKNOWN;
	for(size_t i = 0; i < filters->key_count; i++){
		const struct channel_key *key = &filters->keys[i];
		int len, tail;
		if(EVP_DecryptInit_ex(ctx, key->cipher, NULL, key->bytes, nonce) != 1
				|| EVP_DecryptUpdate(ctx, plain, &len, packet->encrypted.data, (int)packet->encrypted.len) != 1
				|| EVP_DecryptFinal_ex(ctx, plain + len, &tail) != 1){
			continue;
		}
		Meshtastic__Data *data = meshtastic__data__unpack(NULL, len + tail, plain);
		if(!data){
			continue;
		}
		bool valid = valid_data(data);
		if(valid){
			*psk = PSK_DEFAULT;
			result = filter_data(filters, data, public_channel);
		}
		meshtastic__data__free_unpacked(data, NULL);
		if(valid){
			break;
		}
	}
done:
	OPENSSL_clear_free(plain, packet->encrypted.len + EVP_MAX_BLOCK_LENGTH);
	EVP_CIPHER_CTX_free(ctx);
	return result;
}

enum filter_result filter_content(const struct filters *filters, const Meshtastic__ServiceEnvelope *envelope,
		const char *topic, enum psk_result *psk)
{
	*psk = PSK_UNCHECKED;
	bool public_channel = false;
	for(const char *name = filters->channels; *name; name += strlen(name) + 1){
		if(filters->all_channels || strcmp(name, envelope->channel_id) == 0){
			public_channel = true;
			break;
		}
	}
	/* Firmware uses the primary channel name even for public map reports. */
	if(!public_channel && (!filters->meshmap.enabled || !strstr(topic, "/2/map/"))){
		return FILTER_PASS;
	}
	const Meshtastic__MeshPacket *packet = envelope->packet;
	if(packet->payload_variant_case == MESHTASTIC__MESH_PACKET__PAYLOAD_VARIANT_DECODED){
		return filter_data(filters, packet->decoded, public_channel);
	}
	return check_encrypted(filters, packet, public_channel, psk);
}
