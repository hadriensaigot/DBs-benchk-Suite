#include "Snap.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <chrono>
#include <filesystem>

// ------------------------------------------------------------
// Load US Patent Citations as Directed Graph
// ------------------------------------------------------------
PNGraph LoadPatentGraph(const char* filename, long long& edgesLoaded) {
    PNGraph G = TNGraph::New();
    std::ifstream in(filename);

    if (!in) {
        return G;
    }


    std::string line;
    edgesLoaded = 0;

    // Skip header if present
    std::getline(in, line);
    if (line.find('#') == std::string::npos &&
        line.find("FromNodeId") == std::string::npos)
    {
        std::stringstream ss(line);
        int from, to;
        ss >> from >> to;

        if (!G->IsNode(from)) G->AddNode(from);
        if (!G->IsNode(to))   G->AddNode(to);
        G->AddEdge(from, to);
        edgesLoaded++;
    }

    while (std::getline(in, line)) {
        if (line.size() < 2 || line[0] == '#') continue;

        std::stringstream ss(line);
        int from, to;
        ss >> from >> to;

        if (!G->IsNode(from)) G->AddNode(from);
        if (!G->IsNode(to))   G->AddNode(to);

        if (!G->IsEdge(from, to)) {
            G->AddEdge(from, to);
            edgesLoaded++;
        }
    }

    return G;
}

// ------------------------------------------------------------
// Extract Largest Weakly Connected Component
// ------------------------------------------------------------
PNGraph BenchmarkPatentLCC(
    PNGraph& G,
    double& lwccTimeSec,
    int& lwccNodes,
    int& lwccEdges)
{

    auto t0 = std::chrono::high_resolution_clock::now();
    PNGraph Lcc = TSnap::GetMxWcc(G);
    auto t1 = std::chrono::high_resolution_clock::now();

    lwccTimeSec = std::chrono::duration<double>(t1 - t0).count();
    lwccNodes   = Lcc->GetNodes();
    lwccEdges   = Lcc->GetEdges();

    return Lcc;
}

// ------------------------------------------------------------
// Benchmark BFS (undirected) on LWCC
// ------------------------------------------------------------
void BenchmarkPatentBFS(
    PNGraph& G,
    int& bfsStartNode,
    double& bfsTimeSec,
    int& bfsNodesReached)
{
   
    bfsStartNode = G->GetRndNId();

    auto t0 = std::chrono::high_resolution_clock::now();
    TIntH DistH;
    TSnap::GetShortPath(G, bfsStartNode, DistH, false);
    auto t1 = std::chrono::high_resolution_clock::now();

    bfsTimeSec = std::chrono::duration<double>(t1 - t0).count();
    bfsNodesReached = DistH.Len();

   
}

// ------------------------------------------------------------
// Append results to CSV
// ------------------------------------------------------------
void AppendCSV(
    const std::string& csvFile,
    const char* dataset,
    long long edgesLoaded,
    double loadTime,
    int nodesTotal,
    int edgesTotal,
    double lwccTime,
    int lwccNodes,
    int lwccEdges,
    int bfsStart,
    double bfsTime,
    int bfsReached)
{
    std::ifstream test(csvFile);
    const bool writeHeader = !test.good();
    test.close();


    std::ofstream csv(csvFile, std::ios::app);

    if (writeHeader) {
        csv << "dataset,edges_loaded,load_time_sec,"
               "nodes_total,edges_total,"
               "lwcc_time_sec,lwcc_nodes,lwcc_edges,"
               "bfs_start_node,bfs_time_sec,bfs_nodes_reached\n";
    }

    csv << dataset << ","
        << edgesLoaded << ","
        << loadTime << ","
        << nodesTotal << ","
        << edgesTotal << ","
        << lwccTime << ","
        << lwccNodes << ","
        << lwccEdges << ","
        << bfsStart << ","
        << bfsTime << ","
        << bfsReached << "\n";
}

// ------------------------------------------------------------
// MAIN
// ------------------------------------------------------------
int main(int argc, char* argv[]) {

    if (argc < 2) {
        printf("Usage: %s <Cit-Patents.txt> [output.csv]\n", argv[0]);
        return 1;
    }

    const char* fname = argv[1];

    // Optional CSV output argument
    std::string csvOut = (argc >= 3) ? argv[2] : "benchmark_results.csv";

    // -----------------------------
    // Load graph
    // -----------------------------
    long long edgesLoaded = 0;
    auto t0 = std::chrono::high_resolution_clock::now();
    PNGraph G = LoadPatentGraph(fname, edgesLoaded);
    auto t1 = std::chrono::high_resolution_clock::now();

    double loadSec = std::chrono::duration<double>(t1 - t0).count();
    int nodesTotal = G->GetNodes();
    int edgesTotal = G->GetEdges();

    // -----------------------------
    // LWCC
    // -----------------------------
    double lwccTime = 0.0;
    int lwccNodes = 0, lwccEdges = 0;
    PNGraph LWCC = BenchmarkPatentLCC(G, lwccTime, lwccNodes, lwccEdges);

    // -----------------------------
    // BFS on LWCC
    // -----------------------------
    int bfsStart = -1, bfsReached = 0;
    double bfsTime = 0.0;
    BenchmarkPatentBFS(LWCC, bfsStart, bfsTime, bfsReached);

    // -----------------------------
    // Save CSV (NOTE: AppendCSV must accept csvOut)
    // -----------------------------
    AppendCSV(
        csvOut,          // <--- NEW FIRST ARG
        fname,
        edgesLoaded,
        loadSec,
        nodesTotal,
        edgesTotal,
        lwccTime,
        lwccNodes,
        lwccEdges,
        bfsStart,
        bfsTime,
        bfsReached
    );

    printf("..");
    return 0;
}
