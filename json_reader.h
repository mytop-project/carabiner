#pragma once

// A small JSON reader for the few JSON files carabiner shares with KDE: KWin's custom tile layouts
// (kwinrc [Tiling] tiles=) and KWin's display list (kwinoutputconfig.json). It reads RFC 8259 JSON
// into a tree; nothing here writes JSON. Carabiner has no JSON library, and these files are small.
//
// Limits: 1 MiB of text, 64 levels of nesting. Duplicate object keys are kept; json_get returns the
// first. Numbers are doubles.

#include <stdbool.h>
#include <stddef.h>

enum json_type { JSON_NULL, JSON_BOOL, JSON_NUMBER, JSON_STRING, JSON_ARRAY, JSON_OBJECT };

struct json_value {
    enum json_type type;
    bool boolean;
    double number;
    char *string;                // JSON_STRING: UTF-8, NUL-terminated (a \u0000 ends it early)
    struct json_value *items;    // JSON_ARRAY and JSON_OBJECT: `count` values
    char **keys;                 // JSON_OBJECT: the key of each item
    size_t count;
};

// The whole of `text` as one value; NULL when it is not valid JSON or is over the limits.
struct json_value *json_parse(const char *text);
void json_free(struct json_value *value);

// The member `key` of an object; NULL when `object` is not an object or has no such member.
const struct json_value *json_get(const struct json_value *object, const char *key);
// The string, or NULL when `value` is not a string.
const char *json_string(const struct json_value *value);
// Whether `value` is a number; the number goes to `out`.
bool json_number(const struct json_value *value, double *out);
