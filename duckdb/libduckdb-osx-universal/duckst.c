// merge_js_concat.c
// Merge multiple JS files by concatenating the INSIDES of each
// `module.exports = { ... };` block into one single exported object.
//
// Example:
//   in:  module.exports = { a:1 }; module.exports = { b:2 };
//   out: module.exports = { a:1, b:2 };

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>

static void die(const char *msg) {
    fprintf(stderr, "Error: %s (%s)\n", msg, strerror(errno));
    exit(1);
}

static char *read_all(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open input file");

    if (fseek(f, 0, SEEK_END) != 0) die("fseek failed");
    long sz = ftell(f);
    if (sz < 0) die("ftell failed");
    if (fseek(f, 0, SEEK_SET) != 0) die("fseek failed");

    char *buf = (char*)malloc((size_t)sz + 1);
    if (!buf) die("malloc failed");

    size_t n = fread(buf, 1, (size_t)sz, f);
    if (n != (size_t)sz && ferror(f)) die("fread failed");
    buf[n] = '\0';

    fclose(f);
    if (out_len) *out_len = n;
    return buf;
}

static void trim_ws(char **start, char **end) {
    while (*start < *end && isspace((unsigned char)**start)) (*start)++;
    while (*end > *start && isspace((unsigned char)*((*end) - 1))) (*end)--;
}

// Extract all `{ ... }` payloads that follow "module.exports" from a JS buffer,
// appending each payload (inside braces only) into `*acc` separated by ", ".
static void append_exports_payloads(const char *js, char **acc, size_t *acc_len, size_t *acc_cap) {
    const char *p = js;

    while ((p = strstr(p, "module.exports")) != NULL) {
        // Find first '{' after module.exports
        const char *lb = strchr(p, '{');
        if (!lb) break;

        // Find matching '}' (brace depth, in case there are braces in strings this won't be perfect,
        // but for your generated benchmark files it's exactly what we need.)
        int depth = 0;
        const char *q = lb;
        const char *rb = NULL;

        for (; *q; q++) {
            if (*q == '{') depth++;
            else if (*q == '}') {
                depth--;
                if (depth == 0) { rb = q; break; }
            }
        }
        if (!rb) break;

        // Payload is between lb+1 and rb (exclusive)
        char *s = (char*)(lb + 1);
        char *e = (char*)rb;

        trim_ws(&s, &e);

        // Remove trailing commas in payload (e.g. "a:1,")
        while (e > s) {
            char c = *(e - 1);
            if (isspace((unsigned char)c)) { e--; continue; }
            if (c == ',') { e--; continue; }
            break;
        }

        size_t payload_len = (size_t)(e - s);
        if (payload_len > 0) {
            // Ensure capacity for: maybe separator + payload
            size_t extra = payload_len + 2; // ", " worst-case
            if (*acc_len + extra + 1 > *acc_cap) {
                size_t new_cap = (*acc_cap == 0) ? 4096 : (*acc_cap * 2);
                while (new_cap < *acc_len + extra + 1) new_cap *= 2;
                char *new_buf = (char*)realloc(*acc, new_cap);
                if (!new_buf) die("realloc failed");
                *acc = new_buf;
                *acc_cap = new_cap;
            }

            // Add separator if needed
            if (*acc_len > 0) {
                (*acc)[(*acc_len)++] = ',';
                (*acc)[(*acc_len)++] = ' ';
            }

            memcpy(*acc + *acc_len, s, payload_len);
            *acc_len += payload_len;
            (*acc)[*acc_len] = '\0';
        }

        // Continue searching after rb
        p = rb + 1;
    }
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s output.js input1.js input2.js [input3.js ...]\n", argv[0]);
        return 1;
    }

    const char *out_path = argv[1];

    char *acc = NULL;
    size_t acc_len = 0, acc_cap = 0;

    for (int i = 2; i < argc; i++) {
        size_t n = 0;
        char *buf = read_all(argv[i], &n);
        append_exports_payloads(buf, &acc, &acc_len, &acc_cap);
        free(buf);
    }

    FILE *out = fopen(out_path, "wb");
    if (!out) die("cannot open output file");

    // Write exactly in the format you requested (single-line, no extra spaces/newlines)
    fprintf(out, "module.exports = { ");
    if (acc && acc_len > 0) {
        fwrite(acc, 1, acc_len, out);
    }
    fprintf(out, "};");

    fclose(out);
    free(acc);

    return 0;
}
