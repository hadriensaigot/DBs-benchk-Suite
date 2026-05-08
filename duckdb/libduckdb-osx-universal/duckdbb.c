// h2b_duckdb.c  (bench_selection_gaussian -> writes _tmp/in2.js)
// DuckDB version of the Redis benchmark.
//
// Build (example):
//   gcc -O2 -Wall -Wextra h2b_duckdb.c -o h2b_duckdb -I. -L. -lduckdb -Wl,-rpath,@loader_path
//
// Run:
//   ./h2b_duckdb 0 dataset/DB01.csv
//   ./h2b_duckdb 1 dataset/DB01.csv

#define _POSIX_C_SOURCE 200809L
#include "duckdb.h"

#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>

static void ensure_tmp_dir(void) {
    struct stat st;
    if (stat("_tmp", &st) == -1) {
        if (mkdir("_tmp", 0755) != 0) {
            fprintf(stderr, "Error: cannot create _tmp directory (%s)\n", strerror(errno));
            exit(1);
        }
    }
}

static long long now_us(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000000LL + (long long)tv.tv_usec;
}

static int gaussian_key(int rows) {
    static int seeded = 0;
    if (!seeded) { srand(42); seeded = 1; }

    double u1 = (rand() + 1.0) / (RAND_MAX + 1.0);
    double u2 = (rand() + 1.0) / (RAND_MAX + 1.0);
    double z  = sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);

    int key = (int)(rows / 2.0 + (rows / 6.0) * z);
    if (key < 1) key = 1;
    if (key > rows) key = rows;
    return key;
}

static void write_js_result(const char *dataset_path, long long rows, long long total_us, double avg_us) {
    (void)dataset_path;
    ensure_tmp_dir();

    const char *out_path = "_tmp/in2.js";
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
    long long cnt = duckdb_value_int64(&res, 0, 0);
    duckdb_destroy_result(&res);
    return cnt;
}

/*
 * Gaussian point lookups:
 * We assume we have a synthetic row id generated via row_number().
 * Query pattern: SELECT * FROM t_idx WHERE rid = ?
 *
 * Prepared statement avoids parsing cost each iteration.
 */
static long long query_select_gaussian(duckdb_connection con, int rows) {
    // Prepare once
    duckdb_prepared_statement stmt;
    if (duckdb_prepare(con, "SELECT * FROM t_idx WHERE rid = ?;", &stmt) != DuckDBSuccess) {
        die_duckdb("duckdb_prepare", NULL);
    }

    long long t0 = now_us();

    for (int i = 0; i < rows; i++) {
        int rid = gaussian_key(rows);

        // bind parameter 1
        if (duckdb_bind_int32(stmt, 1, rid) != DuckDBSuccess) {
            duckdb_destroy_prepare(&stmt);
            die_duckdb("duckdb_bind_int32", NULL);
        }

        duckdb_result res;
        if (duckdb_execute_prepared(stmt, &res) != DuckDBSuccess) {
            duckdb_destroy_prepare(&stmt);
            die_duckdb("duckdb_execute_prepared", &res);
        }

        // Touch the row (if any) to ensure materialization
        idx_t rcount = duckdb_row_count(&res);
        idx_t ccount = duckdb_column_count(&res);
        for (idx_t r = 0; r < rcount; r++) {
            for (idx_t c = 0; c < ccount; c++) {
                char *s = duckdb_value_varchar(&res, r, c);
                duckdb_free(s);
            }
        }

        duckdb_destroy_result(&res);
    }

    long long elapsed = now_us() - t0;

    duckdb_destroy_prepare(&stmt);
    return elapsed;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        printf("Usage: %s 0|1 dataset.csv\n", argv[0]);
        return 1;
    }

    bool persistent = atoi(argv[1]) == 1;
    const char *dataset_path = argv[2];

    ensure_tmp_dir();

    const char *db_path = persistent ? "_tmp/duckdb_h2b.db" : NULL; // NULL=in-memory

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

    // Reload each run
    exec_sql(con, "DROP TABLE IF EXISTS t;");
    exec_sql(con, "DROP TABLE IF EXISTS t_idx;");

    // Load CSV (assumes HEADER=TRUE like your Redis schema read did)
    // If your CSV has no header, change HEADER=TRUE -> FALSE.
    char load_sql[2048];
    snprintf(load_sql, sizeof(load_sql),
             "CREATE TABLE t AS SELECT * FROM read_csv_auto('%s', HEADER=TRUE);",
             dataset_path);
    exec_sql(con, load_sql);

    long long row_count_ll = query_count_rows(con);
    if (row_count_ll <= 0) {
        fprintf(stderr, "ERROR: no rows loaded from %s\n", dataset_path);
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }
    if (row_count_ll > INT32_MAX) {
        fprintf(stderr, "ERROR: too many rows for this benchmark (%lld)\n", row_count_ll);
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }

    int row_count = (int)row_count_ll;

    // Create an indexed table with a stable row id for point lookups
    // rid runs 1..N to match gaussian_key()
    exec_sql(con,
        "CREATE TABLE t_idx AS "
        "SELECT row_number() OVER ()::INTEGER AS rid, * FROM t;"
    );

    // Optional but helpful for point lookups:
    exec_sql(con, "CREATE INDEX idx_rid ON t_idx(rid);");

    long long total_us = query_select_gaussian(con, row_count);
    double avg_us = (double)total_us / (double)row_count;

    write_js_result(dataset_path, row_count_ll, total_us, avg_us);

    duckdb_disconnect(&con);
    duckdb_close(&db);
    return 0;
}
