// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#include "hop_limit.h"
#include "meshtastic/mqtt.pb-c.h"

#include <stdbool.h>

static bool read_varint(
		const uint8_t *data,
		size_t data_length,
		size_t *offset,
		uint64_t *value,
		size_t *value_start,
		size_t *value_length)
{
	uint64_t result = 0;
	size_t start = *offset;

	for(unsigned int i = 0; i < 10; i++){
		uint8_t byte;

		if(*offset >= data_length){
			return false;
		}

		byte = data[(*offset)++];
		if(i == 9 && (byte & 0xFEU) != 0){
			return false;
		}

		result |= (uint64_t)(byte & 0x7FU) << (7U * i);
		if((byte & 0x80U) == 0){
			*value = result;
			*value_start = start;
			*value_length = *offset - start;
			return true;
		}
	}

	return false;
}

static bool read_field_key(
		const uint8_t *data,
		size_t data_length,
		size_t *offset,
		uint32_t *field_number,
		uint8_t *wire_type)
{
	uint64_t key;
	size_t key_start;
	size_t key_length;

	if(!read_varint(data, data_length, offset, &key, &key_start, &key_length)
			|| key > UINT32_MAX){
		return false;
	}

	(void)key_start;
	(void)key_length;

	*field_number = (uint32_t)(key >> 3);
	*wire_type = (uint8_t)(key & 0x07U);
	return *field_number != 0;
}

static bool skip_field(
		const uint8_t *data,
		size_t data_length,
		size_t *offset,
		uint8_t wire_type)
{
	uint64_t field_length;
	size_t value_start;
	size_t value_length;

	switch(wire_type){
		case 0:
			return read_varint(
					data,
					data_length,
					offset,
					&field_length,
					&value_start,
					&value_length);
		case 1:
			if(data_length - *offset < 8){
				return false;
			}
			*offset += 8;
			return true;
		case 2:
			if(!read_varint(
					data,
					data_length,
					offset,
					&field_length,
					&value_start,
					&value_length)
					|| field_length > data_length - *offset){
				return false;
			}
			*offset += (size_t)field_length;
			return true;
		case 5:
			if(data_length - *offset < 4){
				return false;
			}
			*offset += 4;
			return true;
		default:
			return false;
	}
}

static bool read_delimited_field(
		const uint8_t *data,
		size_t data_length,
		size_t *offset,
		size_t *field_start,
		size_t *field_length)
{
	uint64_t length;
	size_t value_start;
	size_t value_length;

	if(!read_varint(
			data,
			data_length,
			offset,
			&length,
			&value_start,
			&value_length)
			|| length > data_length - *offset){
		return false;
	}

	*field_start = *offset;
	*field_length = (size_t)length;
	*offset += (size_t)length;
	return true;
}

static void write_hops(uint8_t *value, size_t length, uint8_t hops)
{
	/* Preserve the original varint width and envelope length. */
	for(size_t i = 0; i + 1 < length; i++){
		value[i] = 0x80U;
	}
	value[length - 1] = 0;
	value[0] |= hops;
}

static bool process_mesh_packet(
		uint8_t *packet,
		size_t packet_length,
		uint8_t limit,
		bool modify,
		bool *changed)
{
	const ProtobufCFieldDescriptor *field = protobuf_c_message_descriptor_get_field_by_name(
			&meshtastic__mesh_packet__descriptor, "hop_limit");
	const ProtobufCFieldDescriptor *start = protobuf_c_message_descriptor_get_field_by_name(
			&meshtastic__mesh_packet__descriptor, "hop_start");
	if(!field || !start){
		return false;
	}
	size_t offset = 0;
	uint32_t remaining = 0, initial = 0;
	size_t start_offset = 0, start_length = 0;

	while(offset < packet_length){
		uint32_t field_number;
		uint8_t wire_type;

		if(!read_field_key(
				packet,
				packet_length,
				&offset,
				&field_number,
				&wire_type)){
			return false;
		}

		if(wire_type == 0 && (field_number == field->id || field_number == start->id)){
			uint64_t hops;
			size_t value_start;
			size_t value_length;

			if(!read_varint(
					packet,
					packet_length,
					&offset,
					&hops,
					&value_start,
					&value_length)
					|| hops > UINT32_MAX){
				return false;
			}

			if(field_number == start->id && limit != 0){
				initial = (uint32_t)hops;
				start_offset = value_start;
				start_length = value_length;
				continue;
			}
			remaining = (uint32_t)hops;
			if(hops > limit){
				*changed = true;
				if(modify){
					write_hops(packet + value_start, value_length, limit);
				}
			}
		}else if(!skip_field(packet, packet_length, &offset, wire_type)){
			return false;
		}
	}

	/* Keep hop_start - hop_limit independent of the broker's reduction. */
	if(modify && remaining > limit && initial >= remaining && initial <= 7){
		write_hops(packet + start_offset, start_length, initial - remaining + limit);
	}
	return true;
}

static bool process_service_envelope_packets(
		uint8_t *payload,
		size_t payload_length,
		uint8_t limit,
		bool modify,
		bool *changed)
{
	const ProtobufCFieldDescriptor *field = protobuf_c_message_descriptor_get_field_by_name(
			&meshtastic__service_envelope__descriptor, "packet");
	if(!field){
		return false;
	}
	size_t offset = 0;

	while(offset < payload_length){
		uint32_t field_number;
		uint8_t wire_type;

		if(!read_field_key(
				payload,
				payload_length,
				&offset,
				&field_number,
				&wire_type)){
			return false;
		}

		if(field_number == field->id && wire_type == 2){
			size_t packet_start;
			size_t packet_length;

			if(!read_delimited_field(
					payload,
					payload_length,
					&offset,
					&packet_start,
					&packet_length)
					|| !process_mesh_packet(
							payload + packet_start,
							packet_length,
							limit,
							modify,
							changed)){
				return false;
			}
		}else if(!skip_field(payload, payload_length, &offset, wire_type)){
			return false;
		}
	}

	return true;
}

enum hop_limit_result meshtastic_enforce_hop_limit(
		uint8_t *payload, size_t payload_length, uint8_t limit)
{
	bool changed = false;
	if(!process_service_envelope_packets(payload, payload_length, limit, false, &changed)){
		return HOP_LIMIT_MALFORMED;
	}
	if(!changed){
		return HOP_LIMIT_UNCHANGED;
	}
	if(!process_service_envelope_packets(payload, payload_length, limit, true, &changed)){
		return HOP_LIMIT_MALFORMED;
	}
	return HOP_LIMIT_MODIFIED;
}
