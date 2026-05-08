// h4b_duckdb.c  (bench_aggregation -> writes _tmp/in4.js)
// DuckDB translation of the Redis aggregation benchmark.
//
// Build (macOS, local libduckdb.dylib in same dir):
//   gcc -O2 -Wall -Wextra h4b_duckdb.c -o h4b_duckdb \
//     -I. -L. -lduckdb -Wl,-rpath,@loader_path
//
// Run:
//   ./h4b_duckdb 0 dataset/DB01.csv
//   ./h4b_duckdb 1 dataset/DB01.csv

#define _POSIX_C_SOURCE 200809L
#include <duckdb.h>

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

    const char *out_path = "_tmp/in4.js";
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
 * Infer schema like your Redis loader:
 * - PRAGMA table_info('t') gives column names
 * - "is_int" determined by scanning first data row as string and checking digits/'-'
 */
static int infer_schema(duckdb_connection con, Column *schema, int *ns_out) {
    duckdb_result info;
    if (duckdb_query(con, "PRAGMA table_info('t');", &info) != DuckDBSuccess) {
        die_duckdb("PRAGMA table_info('t')", &info);
    }

    idx_t nrows = duckdb_row_count(&info);
    int cols = 0;

    for (idx_t r = 0; r < nrows && cols < MAX_COLS; r++) {
        char *name = duckdb_value_varchar(&info, r, 1); // column name
        if (!name) continue;
        strncpy(schema[cols].name, name, sizeof(schema[cols].name) - 1);
        schema[cols].name[sizeof(schema[cols].name) - 1] = '\0';
        schema[cols].is_int = 0;
        duckdb_free(name);
        cols++;
    }

    duckdb_destroy_result(&info);
    *ns_out = cols;

    if (cols == 0) return 0;

    // First data row
    duckdb_result r1;
    if (duckdb_query(con, "SELECT * FROM t LIMIT 1;", &r1) != DuckDBSuccess) {
        die_duckdb("SELECT * FROM t LIMIT 1", &r1);
    }
    if (duckdb_row_count(&r1) < 1) {
        duckdb_destroy_result(&r1);
        fprintf(stderr, "No data rows\n");
        return 0;
    }

    for (int c = 0; c < cols; c++) {
        char *v = duckdb_value_varchar(&r1, 0, c);
        if (!v) { schema[c].is_int = 0; continue; }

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
 * Aggregation benchmark:
 *   global_sum = sum over all rows of all int columns
 *
 * In DuckDB the closest equivalent is a single SQL aggregation query:
 *   SELECT SUM(CAST(c1 AS BIGINT)) + SUM(CAST(c2 AS BIGINT)) + ...
 *
 * We time that query.
 */
static long long query_aggregation(duckdb_connection con, Column *schema, int ns) {
    // Build expression: COALESCE(SUM(CAST("col" AS BIGINT)),0) + ...
    char expr[8192];
    expr[0] = '\0';

    int first = 1;
    for (int i = 0; i < ns; i++) {
        if (!schema[i].is_int) continue;

        char term[256];
        snprintf(term, sizeof(term),
                 "COALESCE(SUM(CAST(\"%s\" AS BIGINT)), 0)",
                 schema[i].name);

        if (first) {
            strncat(expr, term, sizeof(expr) - strlen(expr) - 1);
            first = 0;
        } else {
            strncat(expr, " + ", sizeof(expr) - strlen(expr) - 1);
            strncat(expr, term, sizeof(expr) - strlen(expr) - 1);
        }
    }

    if (first) {
        strncpy(expr, "0", sizeof(expr) - 1);
        expr[sizeof(expr) - 1] = '\0';
    }

    char sql[9000];
    snprintf(sql, sizeof(sql), "SELECT %s AS global_sum FROM t;", expr);

    long long t0 = now_us();

    duckdb_result res;
    if (duckdb_query(con, sql, &res) != DuckDBSuccess) {
        die_duckdb("aggregation query failed", &res);
    }

    // Touch the result to ensure execution happened
    if (duckdb_row_count(&res) > 0) {
        (void)duckdb_value_int64(&res, 0, 0);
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

    ensure_tmp_dir();

    const char *db_path = persistent ? "_tmp/duckdb_h4b.db" : NULL;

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

    // Load CSV into t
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

    Column schema[MAX_COLS];
    int ns = 0;
    if (!infer_schema(con, schema, &ns)) {
        fprintf(stderr, "ERROR: could not infer schema\n");
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }

    long long total_us = query_aggregation(con, schema, ns);
    double avg_us = (double)total_us / (double)row_count_ll;

    write_js_result(dataset_path, row_count_ll, total_us, avg_us);

    duckdb_disconnect(&con);
    duckdb_close(&db);
    return 0;
}
