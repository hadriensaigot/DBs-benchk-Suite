#include "Snap.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <chrono>

// Simple stable string->int mapping using SNAP hash
static int GetOrAddId(THash<TStr, TInt>& Map, const TStr& Key) {
  int idx = Map.GetKeyId(Key);
  if (idx == -1) { Map.AddDat(Key, Map.Len()); return Map.Len()-1; }
  return Map[idx];
}

// ------------------------------------------------------------
// Load Query-Page Bipartite Graph from block format
// Format:
// P <url>
// T <timestamp>
// Q <query text>
// Q <query text>
// (blank line)
// ------------------------------------------------------------
PNGraph LoadQueryPageGraph(const char* filename) {
  PNGraph G = TNGraph::New();
  std::ifstream in(filename);
  if (!in) { printf("ERROR: Cannot open file %s\n", filename); return G; }

  printf("Loading Query-Page Graph...\n");

  THash<TStr, TInt> NodeId;  // string -> int id
  TStr curPageKey;
  bool havePage = false;
  long long edgeCount = 0;

  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) { havePage = false; curPageKey.Clr(); continue; }
    if (line.size() < 2) continue;

    char tag = line[0];
    if (tag != 'P' && tag != 'T' && tag != 'Q') continue;
    if (line.size() < 3 || line[1] != '\t') {
      // Some datasets use space instead of tab; handle both
      if (line.size() < 3 || (line[1] != ' ')) continue;
    }

    // value starts after "X\t" or "X "
    size_t pos = (line[1] == '\t') ? 2 : 2;
    std::string val = line.substr(pos);

    if (tag == 'P') {
      // Treat as a "page node"
      curPageKey = TStr("P:") + TStr(val.c_str());
      havePage = true;

      int pId = GetOrAddId(NodeId, curPageKey);
      if (!G->IsNode(pId)) G->AddNode(pId);
    }
    else if (tag == 'Q') {
      if (!havePage) continue; // query without a current page block
      TStr qKey = TStr("Q:") + TStr(val.c_str());

      int qId = GetOrAddId(NodeId, qKey);
      int pId = GetOrAddId(NodeId, curPageKey);

      if (!G->IsNode(qId)) G->AddNode(qId);
      if (!G->IsNode(pId)) G->AddNode(pId);

      // Directed edge Query -> Page (click association)
      if (!G->IsEdge(qId, pId)) {
        G->AddEdge(qId, pId);
        edgeCount++;
      }
    }
    else if (tag == 'T') {
      // timestamp: ignore for now (you can store as attribute in TNEANet if desired)
      continue;
    }
  }

  printf("Loaded nodes=%d edges=%lld\n", G->GetNodes(), edgeCount);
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
// Benchmark BFS from a random node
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

void BenchmarkBFSInLWCC(PNGraph& G) {
  printf("\n=============================================\n");
  printf("        BFS inside the LWCC (sanity)\n");
  printf("=============================================\n");

  PNGraph Lcc = TSnap::GetMxWcc(G);
  printf("LWCC: nodes=%d edges=%d\n", Lcc->GetNodes(), Lcc->GetEdges());

  // pick a start node with degree > 0
  int start = -1;
  for (TNGraph::TNodeI NI = Lcc->BegNI(); NI < Lcc->EndNI(); NI++) {
    if (NI.GetInDeg() + NI.GetOutDeg() > 0) { start = NI.GetId(); break; }
  }
  if (start == -1) { printf("ERROR: LWCC has no edges?\n"); return; }

  auto NI = Lcc->GetNI(start);
  printf("Start node: %d (in=%d out=%d)\n", start, NI.GetInDeg(), NI.GetOutDeg());

  TIntH DistUndir;
  auto t0 = std::chrono::high_resolution_clock::now();
  TSnap::GetShortPath(Lcc, start, DistUndir, false); // undirected reach
  auto t1 = std::chrono::high_resolution_clock::now();

  double sec = std::chrono::duration<double>(t1 - t0).count();
  printf("Undirected BFS in LWCC reached: %d nodes (%.6f sec)\n", DistUndir.Len(), sec);
}


// ------------------------------------------------------------
// MAIN
// ------------------------------------------------------------
int main(int argc, char* argv[]) {
  if (argc < 2) {
    printf("Usage: %s <query_page_blocks.txt>\n", argv[0]);
    return 1;
  }

  const char* fname = argv[1];

  auto t0 = std::chrono::high_resolution_clock::now();
  PNGraph G = LoadQueryPageGraph(fname);
  auto t1 = std::chrono::high_resolution_clock::now();

  double loadSec = std::chrono::duration<double>(t1 - t0).count();
  printf("Graph Load Time: %.6f sec\n", loadSec);
  printf("Graph contains: %d nodes, %d edges\n", G->GetNodes(), G->GetEdges());

  BenchmarkLWCC(G);

  // Like your patents case: show both behaviors
  BenchmarkBFS(G, true);   // directed BFS (Q -> P only)
  BenchmarkBFS(G, false);  // undirected BFS (connectivity sanity)
  BenchmarkBFSInLWCC(G);

  printf("\nBenchmark complete.\n");
  return 0;
}
