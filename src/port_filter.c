// SPDX-FileCopyrightText: 2026 Tero Korpela
// SPDX-License-Identifier: GPL-3.0-only

#include "filters.h"

#include <stdlib.h>
#include <string.h>

bool configure_ports(struct filters *filters, const char *list)
{
	for(;;){
		list += strspn(list, " \t");
		if(*list < '0' || *list > '9'){
			return false;
		}
		char *end;
		unsigned long port = strtoul(list, &end, 10);
		if(port == 0 || port > MESHTASTIC__PORT_NUM__MAX){
			return false;
		}
		filters->ports[port] = true;
		end += strspn(end, " \t");
		if(!*end){
			return true;
		}
		if(*end != ','){
			return false;
		}
		list = end + 1;
	}
}

bool port_allowed(const struct filters *filters, const Meshtastic__Data *data)
{
	return !filters->port_enabled
			|| ((unsigned)data->portnum <= MESHTASTIC__PORT_NUM__MAX
				&& filters->ports[data->portnum]);
}
