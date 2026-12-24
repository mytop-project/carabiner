#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "json_reader.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JSON_TEXT_MAX (1024 * 1024)
#define JSON_DEPTH_MAX 64

struct parser {
    const char *p;
    int depth;
};

static void skip_space(struct parser *parser) {
    while (*parser->p == ' ' || *parser->p == '\t' || *parser->p == '\n' || *parser->p == '\r') parser->p++;
}

static void release(struct json_value *value) {
    if (!value) return;
    free(value->string);
    for (size_t i = 0; i < value->count; i++) {
        release(&value->items[i]);
        if (value->keys) free(value->keys[i]);
    }
    free(value->items);
    free(value->keys);
    memset(value, 0, sizeof(*value));
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool read_hex4(const char *p, uint32_t *out) {
    uint32_t value = 0;
    for (int i = 0; i < 4; i++) {
        const int digit = hex_digit(p[i]);
        if (digit < 0) return false;
        value = value << 4 | (uint32_t)digit;
    }
    *out = value;
    return true;
}

static size_t put_utf8(char *out, uint32_t code) {
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xc0 | code >> 6);
        out[1] = (char)(0x80 | (code & 0x3f));
        return 2;
    }
    if (code < 0x10000) {
        out[0] = (char)(0xe0 | code >> 12);
        out[1] = (char)(0x80 | ((code >> 6) & 0x3f));
        out[2] = (char)(0x80 | (code & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | code >> 18);
    out[1] = (char)(0x80 | ((code >> 12) & 0x3f));
    out[2] = (char)(0x80 | ((code >> 6) & 0x3f));
    out[3] = (char)(0x80 | (code & 0x3f));
    return 4;
}

// A string starting at the opening quote; the result is newly allocated.
static char *read_string(struct parser *parser) {
    if (*parser->p != '"') return NULL;
    const char *start = ++parser->p;
    size_t length = 0;
    for (const char *q = start; *q != '"'; q++) {
        if (!*q || (unsigned char)*q < 0x20) return NULL;
        if (*q == '\\' && q[1]) q++;
        length++;
    }
    // Each escape takes at least two bytes of input and writes at most four bytes of UTF-8 (a surrogate pair is
    // twelve bytes of input), so length * 4 is always enough.
    char *out = malloc(length * 4 + 1);
    if (!out) return NULL;
    size_t n = 0;
    while (*parser->p != '"') {
        char c = *parser->p++;
        if (c != '\\') {
            out[n++] = c;
            continue;
        }
        c = *parser->p++;
        switch (c) {
        case '"': out[n++] = '"'; break;
        case '\\': out[n++] = '\\'; break;
        case '/': out[n++] = '/'; break;
        case 'b': out[n++] = '\b'; break;
        case 'f': out[n++] = '\f'; break;
        case 'n': out[n++] = '\n'; break;
        case 'r': out[n++] = '\r'; break;
        case 't': out[n++] = '\t'; break;
        case 'u': {
            uint32_t code;
            if (!read_hex4(parser->p, &code)) {
                free(out);
                return NULL;
            }
            parser->p += 4;
            if (code >= 0xd800 && code <= 0xdbff) {
                uint32_t low;
                if (parser->p[0] != '\\' || parser->p[1] != 'u' || !read_hex4(parser->p + 2, &low)
                        || low < 0xdc00 || low > 0xdfff) {
                    free(out);
                    return NULL;
                }
                parser->p += 6;
                code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
            } else if (code >= 0xdc00 && code <= 0xdfff) {
                free(out);
                return NULL;
            }
            n += put_utf8(out + n, code);
            break;
        }
        default:
            free(out);
            return NULL;
        }
    }
    parser->p++;
    out[n] = '\0';
    return out;
}

static bool read_value(struct parser *parser, struct json_value *out);

static bool grow(struct json_value *value, size_t *capacity, bool with_keys) {
    if (value->count < *capacity) return true;
    const size_t next = *capacity ? *capacity * 2 : 4;
    struct json_value *items = realloc(value->items, next * sizeof(*items));
    if (!items) return false;
    value->items = items;
    if (with_keys) {
        char **keys = realloc(value->keys, next * sizeof(*keys));
        if (!keys) return false;
        value->keys = keys;
    }
    *capacity = next;
    return true;
}

static bool read_array(struct parser *parser, struct json_value *out) {
    out->type = JSON_ARRAY;
    parser->p++;
    skip_space(parser);
    if (*parser->p == ']') {
        parser->p++;
        return true;
    }
    size_t capacity = 0;
    for (;;) {
        if (!grow(out, &capacity, false)) return false;
        memset(&out->items[out->count], 0, sizeof(out->items[0]));
        if (!read_value(parser, &out->items[out->count])) {
            out->count++; // so release() frees the half-read value
            return false;
        }
        out->count++;
        skip_space(parser);
        if (*parser->p == ',') {
            parser->p++;
            continue;
        }
        if (*parser->p != ']') return false;
        parser->p++;
        return true;
    }
}

static bool read_object(struct parser *parser, struct json_value *out) {
    out->type = JSON_OBJECT;
    parser->p++;
    skip_space(parser);
    if (*parser->p == '}') {
        parser->p++;
        return true;
    }
    size_t capacity = 0;
    for (;;) {
        skip_space(parser);
        if (!grow(out, &capacity, true)) return false;
        char *key = read_string(parser);
        if (!key) return false;
        skip_space(parser);
        if (*parser->p != ':') {
            free(key);
            return false;
        }
        parser->p++;
        out->keys[out->count] = key;
        memset(&out->items[out->count], 0, sizeof(out->items[0]));
        if (!read_value(parser, &out->items[out->count])) {
            out->count++; // so release() frees the key and the half-read value
            return false;
        }
        out->count++;
        skip_space(parser);
        if (*parser->p == ',') {
            parser->p++;
            continue;
        }
        if (*parser->p != '}') return false;
        parser->p++;
        return true;
    }
}

static bool read_number(struct parser *parser, struct json_value *out) {
    // RFC 8259's grammar: -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?
    const char *q = parser->p;
    if (*q == '-') q++;
    if (*q == '0') {
        q++;
    } else if (*q >= '1' && *q <= '9') {
        while (isdigit((unsigned char)*q)) q++;
    } else {
        return false;
    }
    if (*q == '.') {
        q++;
        if (!isdigit((unsigned char)*q)) return false;
        while (isdigit((unsigned char)*q)) q++;
    }
    if (*q == 'e' || *q == 'E') {
        q++;
        if (*q == '+' || *q == '-') q++;
        if (!isdigit((unsigned char)*q)) return false;
        while (isdigit((unsigned char)*q)) q++;
    }
    out->type = JSON_NUMBER;
    out->number = strtod(parser->p, NULL);
    parser->p = q;
    return true;
}

static bool literal(struct parser *parser, const char *word) {
    const size_t length = strlen(word);
    if (strncmp(parser->p, word, length) != 0) return false;
    parser->p += length;
    return true;
}

static bool read_value(struct parser *parser, struct json_value *out) {
    skip_space(parser);
    if (++parser->depth > JSON_DEPTH_MAX) return false;
    bool ok;
    switch (*parser->p) {
    case '{': ok = read_object(parser, out); break;
    case '[': ok = read_array(parser, out); break;
    case '"':
        out->type = JSON_STRING;
        out->string = read_string(parser);
        ok = out->string != NULL;
        break;
    case 't': ok = literal(parser, "true"); out->type = JSON_BOOL; out->boolean = true; break;
    case 'f': ok = literal(parser, "false"); out->type = JSON_BOOL; break;
    case 'n': ok = literal(parser, "null"); out->type = JSON_NULL; break;
    default: ok = read_number(parser, out); break;
    }
    parser->depth--;
    return ok;
}

struct json_value *json_parse(const char *text) {
    if (!text || strnlen(text, JSON_TEXT_MAX + 1) > JSON_TEXT_MAX) return NULL;
    struct json_value *value = calloc(1, sizeof(*value));
    if (!value) return NULL;
    struct parser parser = {.p = text};
    if (!read_value(&parser, value)) {
        release(value);
        free(value);
        return NULL;
    }
    skip_space(&parser);
    if (*parser.p) {
        release(value);
        free(value);
        return NULL;
    }
    return value;
}

void json_free(struct json_value *value) {
    if (!value) return;
    release(value);
    free(value);
}

const struct json_value *json_get(const struct json_value *object, const char *key) {
    if (!object || object->type != JSON_OBJECT || !key) return NULL;
    for (size_t i = 0; i < object->count; i++) {
        if (!strcmp(object->keys[i], key)) return &object->items[i];
    }
    return NULL;
}

const char *json_string(const struct json_value *value) {
    return value && value->type == JSON_STRING ? value->string : NULL;
}

bool json_number(const struct json_value *value, double *out) {
    if (!value || value->type != JSON_NUMBER) return false;
    if (out) *out = value->number;
    return true;
}
