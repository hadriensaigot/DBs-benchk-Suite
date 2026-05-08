// merge_csv.c
// Merge two CSV files into one CSV.
// Assumes both CSVs have the same header.
// Header is written once, then all data rows are appended.

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static void die(const char *msg) {
    fprintf(stderr, "Error: %s (%s)\n", msg, strerror(errno));
    exit(1);
}

static void copy_without_header(FILE *in, FILE *out) {
    char *line = NULL;
    size_t cap = 0;

    // Skip header
    if (getline(&line, &cap, in) <= 0) {
        free(line);
        return;
    }

    // Copy remaining lines
    while (getline(&line, &cap, in) > 0) {
        if (fputs(line, out) == EOF) {
            free(line);
            die("write failed");
        }
    }

    free(line);
}

int main(int argc, char **argv) {
    if (argc != 4) {
        fprintf(stderr,
                "Usage: %s input1.csv input2.csv output.csv\n",
                argv[0]);
        return 1;
    }

    const char *in1_path = argv[1];
    const char *in2_path = argv[2];
    const char *out_path = argv[3];

    FILE *in1 = fopen(in1_path, "rb");
    if (!in1) die("cannot open first input file");

    FILE *in2 = fopen(in2_path, "rb");
    if (!in2) die("cannot open second input file");

    FILE *out = fopen(out_path, "wb");
    if (!out) die("cannot open output file");

    // Copy header from first file
    char *header = NULL;
    size_t cap = 0;
    ssize_t len = getline(&header, &cap, in1);
    if (len <= 0) die("failed to read header from first file");

    if (fwrite(header, 1, (size_t)len, out) != (size_t)len)
        die("failed to write header");

    free(header);

    // Copy data rows from first file (excluding header)
    copy_without_header(in1, out);

    // Copy data rows from second file (excluding header)
    copy_without_header(in2, out);

    fclose(in1);
    fclose(in2);
    fclose(out);
    return 0;
}
