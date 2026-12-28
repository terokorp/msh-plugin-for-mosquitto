// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#include "filters.h"

bool position_allowed(const struct filters *filters, const Meshtastic__Data *data)
{
	const struct precision_filter *range;
	uint32_t precision;
	if(data->portnum == MESHTASTIC__PORT_NUM__MAP_REPORT_APP){
		range = &filters->meshmap;
		if(!range->enabled){
			return true;
		}
		Meshtastic__MapReport *report = meshtastic__map_report__unpack(
				NULL, data->payload.len, data->payload.data);
		if(!report){
			return false;
		}
		precision = report->position_precision;
		meshtastic__map_report__free_unpacked(report, NULL);
	}else if(data->portnum == MESHTASTIC__PORT_NUM__POSITION_APP){
		range = &filters->position;
		if(!range->enabled){
			return true;
		}
		Meshtastic__Position *position = meshtastic__position__unpack(
				NULL, data->payload.len, data->payload.data);
		if(!position){
			return false;
		}
		precision = position->precision_bits;
		meshtastic__position__free_unpacked(position, NULL);
	}else{
		return true;
	}
	return precision >= range->min && precision <= range->max;
}
