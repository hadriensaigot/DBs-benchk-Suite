#include "Snap.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <chrono>

// ------------------------------------------------------------
// Load StackOverflow temporal edge list: "src dst timestamp"
// Build a directed simple graph (TNGraph / PNGraph).
// ------------------------------------------------------------
PNGraph LoadSOGraph(const char* filename, const bool DedupEdges=true) {
  PNGraph G = TNGraph::New();
  std::ifstream in(filename);

  if (!in) {
    printf("ERROR: Cannot open file %s\n", filename);
    return G;
  }

  printf("Loading StackOverflow temporal graph...\n");

  std::string line;
  long long linesRead = 0;
  long long edgesAdded = 0;
  long long badLines = 0;
  long long commentOrBlank = 0;

  while (std::getline(in, line)) {
    linesRead++;

    // skip blank lines
    if (line.empty()) { commentOrBlank++; continue; }

    // skip comment lines
    if (line[0] == '#') { commentOrBlank++; continue; }

    std::stringstream ss(line);
    int src, dst;
    long long ts;

    // parse 3 columns
    if (!(ss >> src >> dst >> ts)) {
      badLines++;
      continue;
    }

    if (!G->IsNode(src)) G->AddNode(src);
    if (!G->IsNode(dst)) G->AddNode(dst);

    if (DedupEdges) {
      if (!G->IsEdge(src, dst)) {
        G->AddEdge(src, dst);
        edgesAdded++;
      }
    } else {
      // TNGraph cannot hold parallel edges; duplicates will be ignored internally
      // but IsEdge check is avoided here for speed.
      G->AddEdge(src, dst);
      edgesAdded++;
    }
  }

  printf("Finished reading.\n");
  printf("  lines read: %lld\n", linesRead);
  printf("  skipped blank/comment: %lld\n", commentOrBlank);
  printf("  bad (unparsed) lines: %lld\n", badLines);
  printf("  edges added: %lld\n", edgesAdded);
  printf("  graph: nodes=%d edges=%d\n", G->GetNodes(), G->GetEdges());
  return G;
}

// ------------------------------------------------------------
// Benchmark extraction of Largest Weakly Connected Component
// ------------------------------------------------------------
void BenchmarkLWCC(PNGraph& G) {
  printf("\n=============================================\n");
  printf("      Largest Weakly Connected Component\n");
  printf("=============================================\n");

  printf("Full Graph: %d nodes, %d edges\n", G->GetNodes(), G->GetEdges());

  auto t0 = std::chrono::high_resolution_clock::now();
  PNGraph Lcc = TSnap::GetMxWcc(G);
  auto t1 = std::chrono::high_resolution_clock::now();

  double sec = std::chrono::duration<double>(t1 - t0).count();
  printf("LWCC Extraction Time: %.6f seconds\n", sec);
  printf("LWCC Nodes: %d\n", Lcc->GetNodes());
  printf("LWCC Edges: %d\n", Lcc->GetEdges());
}

// ------------------------------------------------------------
// Benchmark BFS from a random node (directed or undirected)
// Directed=true: follow only out-edges
// Directed=false: treat graph as undirected for reachability
// ------------------------------------------------------------
void BenchmarkBFS(PNGraph& G, const bool Directed) {
  printf("\n=============================================\n");
  printf("            BFS Runtime Benchmark\n");
  printf("=============================================\n");

  int start = G->GetRndNId();
  auto NI = G->GetNI(start);

  printf("Starting BFS from node: %d (in=%d out=%d) directed=%s\n",
         start, NI.GetInDeg(), NI.GetOutDeg(), Directed ? "true" : "false");

  auto t0 = std::chrono::high_resolution_clock::now();
  TIntH DistH;
  TSnap::GetShortPath(G, start, DistH, Directed);
  auto t1 = std::chrono::high_resolution_clock::now();

  double sec = std::chrono::duration<double>(t1 - t0).count();
  printf("BFS Time: %.6f sec\n", sec);
  printf("Nodes reached: %d\n", DistH.Len());
}

// ------------------------------------------------------------
// MAIN
// ------------------------------------------------------------
int main(int argc, char* argv[]) {
  if (argc < 2) {
    printf("Usage: %s <so_edges.txt> [-dedup:0|1]\n", argv[0]);
    return 1;
  }

  const char* fname = argv[1];
  bool dedup = true;
  if (argc >= 3) {
    // simple arg: "-dedup:0" or "-dedup:1"
    std::string a = argv[2];
    if (a.find("-dedup:0") != std::string::npos) dedup = false;
  }

  // Load graph
  auto t0 = std::chrono::high_resolution_clock::now();
  PNGraph G = LoadSOGraph(fname, dedup);
  auto t1 = std::chrono::high_resolution_clock::now();

  double loadSec = std::chrono::duration<double>(t1 - t0).count();
  printf("Graph Load Time: %.6f sec\n", loadSec);

  // Run benchmarks (same style as patents)
  BenchmarkLWCC(G);
  BenchmarkBFS(G, true);   // directed reachability
  BenchmarkBFS(G, false);  // undirected reachability (sanity)

  printf("\nBenchmark complete.\n");
  return 0;
}
