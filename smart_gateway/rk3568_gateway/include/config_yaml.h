#ifndef CONFIG_YAML_H
#define CONFIG_YAML_H

#include "gateway_types.h"

int config_yaml_load(const char *path, GatewayConfig *cfg);
int config_yaml_save_thresholds(const char *path, const GatewayConfig *cfg);

#endif /* CONFIG_YAML_H */
