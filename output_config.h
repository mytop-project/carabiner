#pragma once

#include <stdbool.h>
#include <stddef.h>

struct output_config;

struct output_config *output_config_load(void);
void output_config_destroy(struct output_config *config);
bool output_config_position(const struct output_config *config, const char *name, int *x, int *y);
const char *output_config_primary(char *storage, size_t capacity);
