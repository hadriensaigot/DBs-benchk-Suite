// bench_selection_all_duckdb.c
// DuckDB version of "select all" benchmark (no Redis).
//
// Usage:
//   ./bench_duckdb 0 dataset.csv   # in-memory
//   ./bench_duckdb 1 dataset.csv   # persistent file (_tmp/duckdb_bench.db)
//
// Output:
//   _tmp/in1.js

#define _POSIX_C_SOURCE 200809L
#include "duckdb.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>

static long long now_us(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000000LL + (long long)tv.tv_usec;
}

static void ensure_tmp_dir(void) {
    struct stat st;
    if (stat("_tmp", &st) == -1) {
        if (mkdir("_tmp", 0755) != 0) {
            fprintf(stderr, "ERROR: mkdir _tmp failed: %s\n", strerror(errno));
            exit(1);
        }
    }
}

static const char* basename_no_ext(const char *path, char *out, size_t out_sz) {
    const char *base = strrchr(path, '/');
    base = base ? (base + 1) : path;

    strncpy(out, base, out_sz - 1);
    out[out_sz - 1] = '\0';

    char *dot = strrchr(out, '.');
    if (dot) *dot = '\0';
    return out;
}

static void write_js_result(const char *dataset_path, long long rows, long long total_us, double avg_us) {
    ensure_tmp_dir();

    char stem[256];
    basename_no_ext(dataset_path, stem, sizeof(stem));

    // Keep same filename pattern you used (in1.js)
    char out_path[512];
    snprintf(out_path, sizeof(out_path), "_tmp/in1.js");

    FILE *f = fopen(out_path, "wb");
    if (!f) {
        fprintf(stderr, "Error: cannot write %s (%s)\n", out_path, strerror(errno));
        return;
    }

    fprintf(f, "module.exports = {\n");
    fprintf(f, "  rows: %lld,\n", rows);
    fprintf(f, "  total_us: %lld,\n", total_us);
    fprintf(f, "  avg_us: %.6f\n", avg_us);
    fprintf(f, "};\n");

    fclose(f);
}

static void die_duckdb(const char *msg, duckdb_result *res) {
    if (res) {
        const char *err = duckdb_result_error(res);
        if (err && err[0]) fprintf(stderr, "ERROR: %s: %s\n", msg, err);
        else fprintf(stderr, "ERROR: %s\n", msg);
    } else {
        fprintf(stderr, "ERROR: %s\n", msg);
    }
    exit(1);
}

static void exec_sql(duckdb_connection con, const char *sql) {
    duckdb_result res;
    if (duckdb_query(con, sql, &res) != DuckDBSuccess) {
        die_duckdb(sql, &res);
    }
    duckdb_destroy_result(&res);
}

static long long query_count_rows(duckdb_connection con) {
    duckdb_result res;
    if (duckdb_query(con, "SELECT COUNT(*) FROM t;", &res) != DuckDBSuccess) {
        die_duckdb("SELECT COUNT(*) FROM t", &res);
    }

    if (duckdb_row_count(&res) < 1) {
        duckdb_destroy_result(&res);
        die_duckdb("COUNT(*) returned no rows", NULL);
    }

    // COUNT(*) is BIGINT
    long long cnt = duckdb_value_int64(&res, 0, 0);
    duckdb_destroy_result(&res);
    return cnt;
}

/*
 * Run a full SELECT * and force the engine to materialize results.
 * duckdb_query() materializes the result into duckdb_result; we then
 * iterate through to ensure all pages are touched.
 */
static long long query_select_all_time_us(duckdb_connection con) {
    long long t0 = now_us();

    duckdb_result res;
    if (duckdb_query(con, "SELECT * FROM t;", &res) != DuckDBSuccess) {
        die_duckdb("SELECT * FROM t", &res);
    }

    // Touch all values to make sure work is actually done
    idx_t rows = duckdb_row_count(&res);
    idx_t cols = duckdb_column_count(&res);
    for (idx_t r = 0; r < rows; r++) {
        for (idx_t c = 0; c < cols; c++) {
            // Just fetch as string (safe for any type); free afterward
            char *s = duckdb_value_varchar(&res, r, c);
            duckdb_free(s);
        }
    }

    duckdb_destroy_result(&res);

    return now_us() - t0;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        printf("Usage: %s 0|1 dataset.csv\n", argv[0]);
        return 1;
    }

    bool persistent = atoi(argv[1]) == 1;
    const char *dataset_path = argv[2];

    // Choose DB path based on persistence
    ensure_tmp_dir();
    const char *db_path = persistent ? "_tmp/duckdb_bench.db" : NULL; // NULL = in-memory

    duckdb_database db;
    duckdb_connection con;

    if (duckdb_open(db_path, &db) != DuckDBSuccess) {
        fprintf(stderr, "ERROR: duckdb_open failed (db_path=%s)\n", db_path ? db_path : "in-memory");
        return 1;
    }
    if (duckdb_connect(db, &con) != DuckDBSuccess) {
        fprintf(stderr, "ERROR: duckdb_connect failed\n");
        duckdb_close(&db);
        return 1;
    }

    // Drop and reload table each run
    exec_sql(con, "DROP TABLE IF EXISTS t;");

    // Load CSV into DuckDB table (auto types, header assumed)
    // If your CSV has no header, change HEADER=TRUE -> FALSE.
    char load_sql[2048];
    snprintf(load_sql, sizeof(load_sql),
             "CREATE TABLE t AS SELECT * FROM read_csv_auto('%s', HEADER=TRUE);",
             dataset_path);

    exec_sql(con, load_sql);

    long long row_count = query_count_rows(con);
    if (row_count <= 0) {
        fprintf(stderr, "ERROR: No rows loaded from %s\n", dataset_path);
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }

    // Benchmark SELECT *
    long long total_us = query_select_all_time_us(con);
    double avg_us = (double)total_us / (double)row_count;

    // Write JS result
    write_js_result(dataset_path, row_count, total_us, avg_us);

    // Cleanup
    duckdb_disconnect(&con);
    duckdb_close(&db);

    return 0;
}

