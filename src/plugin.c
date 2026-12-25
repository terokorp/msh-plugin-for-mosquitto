#include <stddef.h>

#include <mosquitto_plugin.h>

mosq_plugin_EXPORT int mosquitto_plugin_version(
		int supported_version_count,
		const int *supported_versions)
{
	if(supported_versions == NULL || supported_version_count < 1){
		return -1;
	}

	for(int i = 0; i < supported_version_count; i++){
		if(supported_versions[i] == 5){
			return 5;
		}
	}

	return -1;
}

mosq_plugin_EXPORT int mosquitto_plugin_init(
		mosquitto_plugin_id_t *identifier,
		void **userdata,
		struct mosquitto_opt *options,
		int option_count)
{
	(void)identifier;
	(void)userdata;
	(void)options;
	(void)option_count;

	return 0;
}

mosq_plugin_EXPORT int mosquitto_plugin_cleanup(
		void *userdata,
		struct mosquitto_opt *options,
		int option_count)
{
	(void)userdata;
	(void)options;
	(void)option_count;

	return 0;
}
