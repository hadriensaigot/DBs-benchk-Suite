// h3b_duckdb.c  (bench_projection -> writes _tmp/in3.js)
// DuckDB translation of the Redis projection benchmark.
//
// Build (macOS, local libduckdb.dylib in same dir):
//   gcc -O2 -Wall -Wextra h3b_duckdb.c -o h3b_duckdb \
//     -I. -L. -lduckdb -Wl,-rpath,@loader_path
//
// Run:
//   ./h3b_duckdb 0 dataset/DB01.csv
//   ./h3b_duckdb 1 dataset/DB01.csv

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

#define MAX_COLS 32

typedef struct {
    char name[64];
    int is_int;
} Column;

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

static void write_js_result(const char *dataset_path, long long rows, long long total_us, double avg_us) {
    (void)dataset_path;
    ensure_tmp_dir();

    const char *out_path = "_tmp/in3.js";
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
 * Detect schema similarly to your Redis loader:
 * - get column names from PRAGMA table_info('t')
 * - decide "is_int" from the first data row by attempting to cast to BIGINT
 */
static int infer_schema(duckdb_connection con, Column *schema, int *ns_out) {
    duckdb_result info;
    if (duckdb_query(con, "PRAGMA table_info('t');", &info) != DuckDBSuccess) {
        die_duckdb("PRAGMA table_info('t')", &info);
    }

    idx_t nrows = duckdb_row_count(&info);
    int cols = 0;

    // table_info columns: cid, name, type, notnull, dflt_value, pk
    for (idx_t r = 0; r < nrows && cols < MAX_COLS; r++) {
        char *name = duckdb_value_varchar(&info, r, 1); // name
        if (!name) continue;
        strncpy(schema[cols].name, name, sizeof(schema[cols].name) - 1);
        schema[cols].name[sizeof(schema[cols].name) - 1] = '\0';
        schema[cols].is_int = 0; // default
        duckdb_free(name);
        cols++;
    }

    duckdb_destroy_result(&info);
    *ns_out = cols;

    if (cols == 0) return 0;

    // Get first row values
    duckdb_result r1;
    if (duckdb_query(con, "SELECT * FROM t LIMIT 1;", &r1) != DuckDBSuccess) {
        die_duckdb("SELECT * FROM t LIMIT 1", &r1);
    }
    if (duckdb_row_count(&r1) < 1) {
        duckdb_destroy_result(&r1);
        fprintf(stderr, "No data rows\n");
        return 0;
    }

    // Decide is_int by checking if value is an integer string.
    for (int c = 0; c < cols; c++) {
        char *v = duckdb_value_varchar(&r1, 0, c);
        if (!v) { schema[c].is_int = 0; continue; }

        // same check as your Redis code: only digits and optional leading '-'
        int ok = 1;
        for (char *p = v; *p; p++) {
            if ((*p < '0' || *p > '9') && *p != '-') { ok = 0; break; }
        }
        schema[c].is_int = ok;

        duckdb_free(v);
    }

    duckdb_destroy_result(&r1);
    return cols;
}

/*
 * Projection benchmark:
 * For each row rid = 1..rows:
 *   SELECT (sum of integer columns) FROM t_idx WHERE rid=?
 *
 * Uses a prepared statement for speed.
 */
static long long query_projection(duckdb_connection con, int rows, Column *schema, int ns) {
    // Build expression: CAST(col AS BIGINT) + CAST(col2 AS BIGINT) + ...
    char expr[8192];
    expr[0] = '\0';

    int first = 1;
    for (int i = 0; i < ns; i++) {
        if (!schema[i].is_int) continue;

        // Quote column names to handle special characters
        char term[256];
        snprintf(term, sizeof(term), "CAST(\"%s\" AS BIGINT)", schema[i].name);

        if (first) {
            strncat(expr, term, sizeof(expr) - strlen(expr) - 1);
            first = 0;
        } else {
            strncat(expr, " + ", sizeof(expr) - strlen(expr) - 1);
            strncat(expr, term, sizeof(expr) - strlen(expr) - 1);
        }
    }

    // If no int columns, just select 0 (still measures lookup overhead)
    if (first) {
        strncpy(expr, "0", sizeof(expr) - 1);
        expr[sizeof(expr) - 1] = '\0';
    }

    char sql[9000];
    snprintf(sql, sizeof(sql), "SELECT %s AS row_sum FROM t_idx WHERE rid = ?;", expr);

    duckdb_prepared_statement stmt;
    if (duckdb_prepare(con, sql, &stmt) != DuckDBSuccess) {
        die_duckdb("duckdb_prepare", NULL);
    }

    long long t0 = now_us();
    for (int rid = 1; rid <= rows; rid++) {
        if (duckdb_bind_int32(stmt, 1, rid) != DuckDBSuccess) {
            duckdb_destroy_prepare(&stmt);
            die_duckdb("duckdb_bind_int32", NULL);
        }

        duckdb_result res;
        if (duckdb_execute_prepared(stmt, &res) != DuckDBSuccess) {
            duckdb_destroy_prepare(&stmt);
            die_duckdb("duckdb_execute_prepared", &res);
        }

        // Touch result
        if (duckdb_row_count(&res) > 0) {
            (void)duckdb_value_int64(&res, 0, 0);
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

    const char *db_path = persistent ? "_tmp/duckdb_h3b.db" : NULL;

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

    exec_sql(con, "DROP TABLE IF EXISTS t;");
    exec_sql(con, "DROP TABLE IF EXISTS t_idx;");

    // Load CSV into table t
    char load_sql[2048];
    snprintf(load_sql, sizeof(load_sql),
             "CREATE TABLE t AS SELECT * FROM read_csv_auto('%s', HEADER=TRUE);",
             dataset_path);
    exec_sql(con, load_sql);

    long long rows_ll = query_count_rows(con);
    if (rows_ll <= 0) {
        fprintf(stderr, "ERROR: no rows loaded from %s\n", dataset_path);
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }
    if (rows_ll > INT32_MAX) {
        fprintf(stderr, "ERROR: too many rows for this benchmark (%lld)\n", rows_ll);
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }
    int rows = (int)rows_ll;

    // Add stable row id for rid=1..N lookups (like row:1..row:N in Redis)
    exec_sql(con,
        "CREATE TABLE t_idx AS "
        "SELECT row_number() OVER ()::INTEGER AS rid, * FROM t;"
    );
    exec_sql(con, "CREATE INDEX idx_rid ON t_idx(rid);");

    Column schema[MAX_COLS];
    int ns = 0;
    if (!infer_schema(con, schema, &ns)) {
        fprintf(stderr, "ERROR: could not infer schema\n");
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }

    long long total_us = query_projection(con, rows, schema, ns);
    double avg_us = (double)total_us / (double)rows;

    write_js_result(dataset_path, rows_ll, total_us, avg_us);

    duckdb_disconnect(&con);
    duckdb_close(&db);
    return 0;
}
