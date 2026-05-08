// neo4j_attach_bench.c
// Attach to an already-running Neo4j, load Movies dataset, measure relationship-load latencies.
//
// Build (macOS):
//   gcc -O2 -Wall -Wextra test-flowneo4j.c -o test-flowneo4j $(curl-config --cflags --libs)
//
// Run (Homebrew Neo4j default import dir):
//   ./test-flowneo4j --dataset-dir datasets/2mb --neo4j-pass <yourpass>
//
// Run (custom import dir):
//   ./test-flowneo4j --dataset-dir datasets/2mb --neo4j-pass <yourpass> --neo4j-import-dir /path/to/neo4j/import
//
// Notes:
//   - dataset-dir is used to sanity-check that CSVs exist locally.
//   - Neo4j LOAD CSV requires files to be accessible in Neo4j's import directory (file:///...).
//   - This tool copies required CSVs into the Neo4j import directory by default.
//     Use --no-copy to disable.

#define _POSIX_C_SOURCE 200809L
#include <curl/curl.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *DEFAULT_URL  = "http://localhost:7474";
static const char *DEFAULT_USER = "neo4j";
static const char *DEFAULT_DB   = "neo4j";
static const int   DEFAULT_WAIT_SECONDS = 5;

// Homebrew Neo4j 2025.12.1 default import dir (your instance)
static const char *DEFAULT_IMPORT_DIR = "/opt/homebrew/Cellar/neo4j/2025.12.1/libexec/import";

static void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static bool dir_exists(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0) && S_ISDIR(st.st_mode);
}

static bool file_exists(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0) && S_ISREG(st.st_mode);
}

// Basic file copy (portable, no system("cp"))
static void copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) die("Cannot open src for copy: %s (%s)", src, strerror(errno));
    FILE *out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        die("Cannot open dst for copy: %s (%s)", dst, strerror(errno));
    }

    char buf[1 << 20]; // 1MB
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            fclose(in);
            fclose(out);
            die("Write failed copying to %s (%s)", dst, strerror(errno));
        }
    }

    if (ferror(in)) {
        fclose(in);
        fclose(out);
        die("Read failed copying from %s (%s)", src, strerror(errno));
    }

    fclose(in);
    fclose(out);
}

// ---------- libcurl helpers ----------
struct buf { char *p; size_t n; };

static size_t write_cb(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsz = size * nmemb;
    struct buf *b = (struct buf *)userp;
    char *np = realloc(b->p, b->n + realsz + 1);
    if (!np) return 0;
    b->p = np;
    memcpy(&(b->p[b->n]), contents, realsz);
    b->n += realsz;
    b->p[b->n] = 0;
    return realsz;
}

static long http_post_json(const char *url, const char *userpass, const char *json, struct buf *out) {
    CURL *curl = curl_easy_init();
    if (!curl) die("curl_easy_init failed");

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");

    out->p = NULL;
    out->n = 0;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERPWD, userpass);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 600L);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        die("curl_easy_perform failed: %s", curl_easy_strerror(res));
    }

    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return code;
}

static bool neo4j_ready(const char *base_url, const char *db, const char *userpass) {
    char url[512];
    snprintf(url, sizeof(url), "%s/db/%s/tx/commit", base_url, db);

    const char *json = "{\"statements\":[{\"statement\":\"RETURN 1 AS ok\"}]}";
    struct buf resp;
    long code = http_post_json(url, userpass, json, &resp);
    bool ok = (code == 200) && resp.p && (strstr(resp.p, "\"errors\":[]") != NULL);
    free(resp.p);
    return ok;
}


#include <sys/types.h> // for mkdir on some systems

static void ensure_dir_exists(const char *path) {
    if (mkdir(path, 0755) != 0) {
        if (errno != EEXIST) die("Cannot create directory %s: %s", path, strerror(errno));
    }
}

static const char* output_file_for_dataset(const char *dataset_dir) {
    // Match the common forms: datasets/10mb, ./datasets/10mb, /abs/.../datasets/10mb, etc.
    if (strstr(dataset_dir, "datasets/10mb") || strstr(dataset_dir, "/10mb")) return "_temp/results/_temp_res1c.csv";
    if (strstr(dataset_dir, "datasets/20mb") || strstr(dataset_dir, "/20mb")) return "_temp/results/_temp_res2c.csv";
    if (strstr(dataset_dir, "datasets/40mb") || strstr(dataset_dir, "/40mb")) return "_temp/results/_temp_res3c.csv";
    if (strstr(dataset_dir, "datasets/80mb") || strstr(dataset_dir, "/80mb")) return "_temp/results/_temp_res4c.csv";
    return "_temp/results/_temp_res_unknown.csv";
}

static void write_latency_csv(
    const char *out_path,
    const char *dataset_dir,
    const char *base_url,
    const char *db,
    const char *import_dir,
    const struct { const char *name; const char *cypher; uint64_t ms; } *rels,
    size_t rels_len
) {
    FILE *f = fopen(out_path, "w");
    if (!f) die("Cannot open output file %s: %s", out_path, strerror(errno));

    // Header
    fprintf(f, "dataset_dir,neo4j_url,neo4j_db,neo4j_import_dir,rel_type,latency_ms,latency_sec\n");

    for (size_t i = 0; i < rels_len; i++) {
        fprintf(f, "%s,%s,%s,%s,%s,%" PRIu64 ",%.6f\n",
                dataset_dir,
                base_url,
                db,
                import_dir,
                rels[i].name,
                rels[i].ms,
                rels[i].ms / 1000.0);
    }

    fclose(f);
}


static void wait_for_neo4j(const char *base_url, const char *db, const char *userpass, int timeout_seconds) {
    uint64_t start = now_ms();
    while (true) {
        if (neo4j_ready(base_url, db, userpass)) return;
        if ((now_ms() - start) > (uint64_t)timeout_seconds * 1000ULL) {
            die("Neo4j not ready at %s after %d seconds", base_url, timeout_seconds);
        }
        usleep(300 * 1000);
    }
}

static bool cypher_exec(const char *base_url, const char *db, const char *userpass, const char *cypher) {
    char url[512];
    snprintf(url, sizeof(url), "%s/db/%s/tx/commit", base_url, db);

    // minimal JSON escaping
    char esc[65536];
    size_t j = 0;
    for (size_t i = 0; cypher[i] && j + 2 < sizeof(esc); i++) {
        if (cypher[i] == '\\' || cypher[i] == '"') esc[j++] = '\\';
        esc[j++] = cypher[i];
    }
    esc[j] = 0;

    char json[70000];
    snprintf(json, sizeof(json), "{\"statements\":[{\"statement\":\"%s\"}]}", esc);

    struct buf resp;
    long code = http_post_json(url, userpass, json, &resp);

    bool ok = (code == 200) && resp.p && (strstr(resp.p, "\"errors\":[]") != NULL);
    if (!ok) {
        fprintf(stderr, "Cypher failed (HTTP %ld)\n", code);
        if (resp.p) fprintf(stderr, "Response: %s\n", resp.p);
    }
    free(resp.p);
    return ok;
}

static uint64_t cypher_exec_timed_ms(const char *base_url, const char *db, const char *userpass, const char *cypher) {
    uint64_t t0 = now_ms();
    if (!cypher_exec(base_url, db, userpass, cypher)) return UINT64_MAX;
    return now_ms() - t0;
}

// ---------- Import Cypher ----------
static const char *CYPHER_CONSTRAINT_PERSON =
    "CREATE CONSTRAINT person_id IF NOT EXISTS FOR (p:Person) REQUIRE p.id IS UNIQUE";

static const char *CYPHER_CONSTRAINT_MOVIE =
    "CREATE CONSTRAINT movie_id IF NOT EXISTS FOR (m:Movie) REQUIRE m.id IS UNIQUE";

static const char *CYPHER_LOAD_PEOPLE =
    "LOAD CSV WITH HEADERS FROM 'file:///peoplebatch_3000000.csv' AS row "
    "MERGE (p:Person {id: toInteger(row.personId)}) "
    "SET p.name = row.name";

static const char *CYPHER_LOAD_MOVIES =
    "LOAD CSV WITH HEADERS FROM 'file:///movies.csv' AS row "
    "MERGE (m:Movie {id: toInteger(row.movieId)}) "
    "SET m.title = row.title";

static const char *CYPHER_LOAD_ACTED_IN =
    "LOAD CSV WITH HEADERS FROM 'file:///FKVN09_r3.csv' AS row "
    "MATCH (p:Person {id: toInteger(row.personId)}) "
    "MATCH (m:Movie  {id: toInteger(row.movieId)}) "
    "MERGE (p)-[:ACTED_IN]->(m)";

static const char *CYPHER_LOAD_DIRECTED =
    "LOAD CSV WITH HEADERS FROM 'file:///GFK093_r2.csv' AS row "
    "MATCH (p:Person {id: toInteger(row.personId)}) "
    "MATCH (m:Movie  {id: toInteger(row.movieId)}) "
    "MERGE (p)-[:DIRECTED]->(m)";

static const char *CYPHER_LOAD_PRODUCED =
    "LOAD CSV WITH HEADERS FROM 'file:///GNJFK_r4.csv' AS row "
    "MATCH (p:Person {id: toInteger(row.personId)}) "
    "MATCH (m:Movie  {id: toInteger(row.movieId)}) "
    "MERGE (p)-[:PRODUCED]->(m)";

static const char *CYPHER_LOAD_WROTE =
    "LOAD CSV WITH HEADERS FROM 'file:///HF389_r1.csv' AS row "
    "MATCH (p:Person {id: toInteger(row.personId)}) "
    "MATCH (m:Movie  {id: toInteger(row.movieId)}) "
    "MERGE (p)-[:WROTE]->(m)";

static const char *CYPHER_COUNTS =
    "MATCH (p:Person) WITH count(p) AS people "
    "MATCH (m:Movie)  WITH people, count(m) AS movies "
    "MATCH ()-[r]->() RETURN people, movies, count(r) AS rels;";

static void usage(const char *argv0) {
    fprintf(stderr,
        "Usage:\n"
        "  %s --dataset-dir <path> --neo4j-pass <pass>\n"
        "     [--neo4j-url <url>] [--neo4j-user <user>] [--neo4j-db <db>]\n"
        "     [--neo4j-import-dir <path>] [--no-copy]\n\n"
        "Options:\n"
        "  --dataset-dir        Local dir containing CSVs (sanity check)\n"
        "  --neo4j-url          Base URL (default: %s)\n"
        "  --neo4j-user         Username (default: %s)\n"
        "  --neo4j-pass         Password (required)\n"
        "  --neo4j-db           Database name (default: %s)\n"
        "  --neo4j-import-dir   Neo4j import dir for file:/// (default: %s)\n"
        "  --no-copy            Do not copy CSVs into neo4j import dir\n",
        argv0, DEFAULT_URL, DEFAULT_USER, DEFAULT_DB, DEFAULT_IMPORT_DIR
    );
}

int main(int argc, char **argv) {
    const char *dataset_dir = NULL;
    const char *base_url = DEFAULT_URL;
    const char *user = DEFAULT_USER;
    const char *pass = NULL;
    const char *db = DEFAULT_DB;
    const char *import_dir = DEFAULT_IMPORT_DIR;
    bool do_copy = true;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dataset-dir") && i + 1 < argc) dataset_dir = argv[++i];
        else if (!strcmp(argv[i], "--neo4j-url") && i + 1 < argc) base_url = argv[++i];
        else if (!strcmp(argv[i], "--neo4j-user") && i + 1 < argc) user = argv[++i];
        else if (!strcmp(argv[i], "--neo4j-pass") && i + 1 < argc) pass = argv[++i];
        else if (!strcmp(argv[i], "--neo4j-db") && i + 1 < argc) db = argv[++i];
        else if (!strcmp(argv[i], "--neo4j-import-dir") && i + 1 < argc) import_dir = argv[++i];
        else if (!strcmp(argv[i], "--no-copy")) do_copy = false;
        else { usage(argv[0]); return 2; }
    }

    if (!dataset_dir || !pass) { usage(argv[0]); return 2; }
    if (!dir_exists(dataset_dir)) die("dataset-dir does not exist: %s", dataset_dir);
    if (!dir_exists(import_dir)) die("neo4j-import-dir does not exist: %s", import_dir);

    // Files referenced by the Cypher LOAD CSV statements above
    const char *req[] = {
        "actors.csv",
        "movies.csv",
        "FKVN09_r3.csv",
        "GFK093_r2.csv",
        "GNJFK_r4.csv",
        "HF389_r1.csv"
    };

    // Sanity check required files exist locally
    char src_path[1024];
    char dst_path[1024];

    for (size_t i = 0; i < sizeof(req)/sizeof(req[0]); i++) {
        snprintf(src_path, sizeof(src_path), "%s/%s", dataset_dir, req[i]);
        if (!file_exists(src_path)) die("Missing required file in dataset-dir: %s", src_path);
    }

    // Ensure Neo4j can read them via file:/// by copying into import dir
    if (do_copy) {
        fprintf(stderr, "Neo4j import dir: %s\n", import_dir);
        for (size_t i = 0; i < sizeof(req)/sizeof(req[0]); i++) {
            snprintf(src_path, sizeof(src_path), "%s/%s", dataset_dir, req[i]);
            snprintf(dst_path, sizeof(dst_path), "%s/%s", import_dir, req[i]);

            if (!file_exists(dst_path)) {
                fprintf(stderr, "Copying %s -> %s\n", src_path, dst_path);
                copy_file(src_path, dst_path);
            } else {
                // If destination exists, keep it (avoid surprises)
            }
        }
    } else {
        fprintf(stderr, "--no-copy set. Ensure files are present in Neo4j import dir: %s\n", import_dir);
    }

    curl_global_init(CURL_GLOBAL_ALL);

    char userpass[256];
    snprintf(userpass, sizeof(userpass), "%s:%s", user, pass);

    fprintf(stderr, "Waiting for Neo4j at %s ...\n", base_url);
    wait_for_neo4j(base_url, db, userpass, DEFAULT_WAIT_SECONDS);

    fprintf(stderr, "Neo4j ready. Creating constraints...\n");
    if (!cypher_exec(base_url, db, userpass, CYPHER_CONSTRAINT_PERSON)) die("Failed to create person constraint");
    if (!cypher_exec(base_url, db, userpass, CYPHER_CONSTRAINT_MOVIE))  die("Failed to create movie constraint");

    // Enable if your dataset really provides peoplebatch_3000000.csv with those headers
    // if (!cypher_exec(base_url, db, userpass, CYPHER_LOAD_PEOPLE)) die("Load people failed");
    if (!cypher_exec(base_url, db, userpass, CYPHER_LOAD_MOVIES)) die("Load movies failed");

    struct { const char *name; const char *cypher; uint64_t ms; } rels[] = {
        {"ACTED_IN",  CYPHER_LOAD_ACTED_IN,  0},
        {"DIRECTED",  CYPHER_LOAD_DIRECTED,  0},
        {"PRODUCED",  CYPHER_LOAD_PRODUCED,  0},
        {"WROTE",     CYPHER_LOAD_WROTE,     0},
    };


    for (size_t i = 0; i < sizeof(rels)/sizeof(rels[0]); i++) {
        uint64_t ms = cypher_exec_timed_ms(base_url, db, userpass, rels[i].cypher);
        if (ms == UINT64_MAX) die("Relationship load failed: %s", rels[i].name);
        rels[i].ms = ms;
    }

    // Write latency report to results/_temp_resNc.csv based on dataset-dir
    ensure_dir_exists("_temp/results");
    const char *out_path = output_file_for_dataset(dataset_dir);

    write_latency_csv(
        out_path,
        dataset_dir,
        base_url,
        db,
        import_dir,
        rels,
        sizeof(rels) / sizeof(rels[0])
    );

    fprintf(stderr, "Saved latency report to %s\n", out_path);


    fprintf(stderr, "Counts query (optional)...\n");
    cypher_exec(base_url, db, userpass, CYPHER_COUNTS);

    curl_global_cleanup();
    return 0;
}
