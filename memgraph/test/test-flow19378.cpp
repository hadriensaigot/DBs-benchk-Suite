#include "Snap.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <chrono>

using namespace TSnap;

// ------------------------------
// Simple C++11-friendly CSV append
// ------------------------------
static void AppendFriendsterCSV(
    const std::string& csvFile,
    const char* dataset,
    long long communities_loaded,
    int nodes_total,
    int edges_total,
    double graph_load_time_sec,

    int bfs_start_node,
    int bfs_tree_nodes,
    int bfs_tree_depth,
    int nodes_at_hop_2,
    int total_reachable_nodes,
    int hop_distribution_length,
    int shortest_path_target,
    int shortest_path_length,

    int full_diameter,
    double effective_diameter,
    double avg_shortest_path,

    int num_components,

    int lcc_nodes,
    int lcc_edges,
    double lcc_extraction_time_sec,

    // component size histogram as a single quoted field:
    // e.g. "2:3193;3:1791;...;2199423:1"
    const std::string& component_size_counts
) {

    // Check if file exists (C++11 compatible)
    std::ifstream test(csvFile.c_str());
    const bool writeHeader = !test.good();
    test.close();

    std::ofstream csv(csvFile.c_str(), std::ios::app);
    if (!csv) {
        return;
    }

    if (writeHeader) {
        csv
          << "dataset,communities_loaded,nodes_total,edges_total,graph_load_time_sec,"
          << "bfs_start_node,bfs_tree_nodes,bfs_tree_depth,nodes_at_hop_2,total_reachable_nodes,hop_distribution_length,"
          << "shortest_path_target,shortest_path_length,"
          << "full_diameter,effective_diameter,avg_shortest_path,"
          << "num_components,lcc_nodes,lcc_edges,lcc_extraction_time_sec,"
          << "component_size_counts\n";
    }

    // Quote the histogram field so commas don't break CSV
    csv
      << dataset << ","
      << communities_loaded << ","
      << nodes_total << ","
      << edges_total << ","
      << graph_load_time_sec << ","
      << bfs_start_node << ","
      << bfs_tree_nodes << ","
      << bfs_tree_depth << ","
      << nodes_at_hop_2 << ","
      << total_reachable_nodes << ","
      << hop_distribution_length << ","
      << shortest_path_target << ","
      << shortest_path_length << ","
      << full_diameter << ","
      << effective_diameter << ","
      << avg_shortest_path << ","
      << num_components << ","
      << lcc_nodes << ","
      << lcc_edges << ","
      << lcc_extraction_time_sec << ","
      << "\"" << component_size_counts << "\""
      << "\n";

    csv.flush();
}

// ---------------------------------------------------------------------
// Result struct to carry all values we want to write to CSV
// ---------------------------------------------------------------------
struct FriendsterRunMetrics {
    // Load phase
    const char* dataset = nullptr;
    long long communities_loaded = 0;
    int nodes_total = 0;
    int edges_total = 0;
    double graph_load_time_sec = 0.0;

    // BFS demo
    int bfs_start_node = -1;
    int bfs_tree_nodes = 0;
    int bfs_tree_depth = 0;
    int nodes_at_hop_2 = 0;
    int total_reachable_nodes = 0;
    int hop_distribution_length = 0;
    int shortest_path_target = -1;
    int shortest_path_length = -1;

    // Diameter estimates
    int full_diameter = 0;
    double effective_diameter = 0.0;
    double avg_shortest_path = 0.0;

    // CC analysis
    int num_components = 0;
    int lcc_nodes = 0;
    int lcc_edges = 0;
    double lcc_extraction_time_sec = 0.0;

    // Component size histogram (packed)
    std::string component_size_counts;
};

// ---------------------------------------------------------------------
// REUSABLE SNAP BFS DEMO LOGIC, but applied to Friendster graph
// Now fills metrics so we can save to CSV.
// ---------------------------------------------------------------------
void DemoBfsFriendster(PUNGraph& G, FriendsterRunMetrics& M) {

    if (G->GetNodes() == 0) {
        return;
    }

    int StartNId = G->BegNI().GetId();  // pick first node
    M.bfs_start_node = StartNId;


    // -------------------------------
    // BFS TREE + subtree properties
    // -------------------------------
    PNGraph GOut = GetBfsTree(G, StartNId, true, false);
    (void)GOut; // suppress unused warning

    int TreeSz = 0, TreeDepth = 0;
    GetSubTreeSz(G, StartNId, true, false, TreeSz, TreeDepth);

    M.bfs_tree_nodes = TreeSz;
    M.bfs_tree_depth = TreeDepth;


    // -------------------------------
    // NODES AT EXACT HOP
    // -------------------------------
    TIntV NIdV;
    const int Hop = 2;
    int NodesAtHop = GetNodesAtHop(
        G, StartNId, Hop,
        NIdV,
        HasGraphFlag(typename PUNGraph::TObj, gfDirected)
    );

    M.nodes_at_hop_2 = NodesAtHop;

    // -------------------------------
    // NODES AT ALL HOPS
    // -------------------------------
    TIntPrV HopCntV;
    int TotalReach = GetNodesAtHops(
        G, StartNId,
        HopCntV,
        HasGraphFlag(typename PUNGraph::TObj, gfDirected)
    );

    M.total_reachable_nodes = TotalReach;
    M.hop_distribution_length = HopCntV.Len();

    // -------------------------------
    // SHORTEST PATH LENGTH
    // -------------------------------
    int RandomDst = G->GetRndNId();
    int SPL = GetShortPath(
        G,
        StartNId,
        RandomDst,
        HasGraphFlag(typename PUNGraph::TObj, gfDirected)
    );

    M.shortest_path_target = RandomDst;
    M.shortest_path_length = SPL;

    // -------------------------------
    // DIAMETERS
    // -------------------------------
    int FullDiam = 0;
    double EffDiam = 0.0, AvgDiam = 0.0;
    const int NTestNodes = 10;

    FullDiam = GetBfsFullDiam(G, NTestNodes, false);
    EffDiam  = GetBfsEffDiam(G, NTestNodes, false);
    GetBfsEffDiam(G, NTestNodes, false, EffDiam, FullDiam, AvgDiam);

    M.full_diameter = FullDiam;
    M.effective_diameter = EffDiam;
    M.avg_shortest_path = AvgDiam;

    printf(".\n");
}

// ---------------------------------------------------------------------
// FRIENDSTER GRAPH LOADING
// Now returns communities_loaded through reference.
// ---------------------------------------------------------------------
PUNGraph LoadFriendsterGraph(const char* fname, long long& communities_loaded) {
    PUNGraph G = TUNGraph::New();
    std::ifstream in(fname);
    std::string line;
    communities_loaded = 0;

    while (std::getline(in, line)) {
        std::stringstream ss(line);
        std::vector<int> comm;
        int id;

        while (ss >> id) {
            if (!G->IsNode(id)) G->AddNode(id);
            comm.push_back(id);
        }

        // Build clique for each community
        for (size_t i = 0; i < comm.size(); i++) {
            for (size_t j = i + 1; j < comm.size(); j++) {
                if (!G->IsEdge(comm[i], comm[j])) {
                    G->AddEdge(comm[i], comm[j]);
                }
            }
        }

        communities_loaded++;
    }

    return G;
}

// ======================================================
// Extract Largest Connected Component (LCC) from Friendster graph
// Now fills metrics (components, histogram, LCC size, extraction time).
// ======================================================
void GetFriendsterLargestCC(PUNGraph& G, FriendsterRunMetrics& M) {

    // ---------------------------------------------------------
    // COUNTS OF CONNECTED COMPONENTS
    // ---------------------------------------------------------
    TIntPrV WccSzCnt;
    GetWccSzCnt(G, WccSzCnt);

    std::ostringstream hist;
    for (int i = 0; i < WccSzCnt.Len(); i++) {
        const int sz = WccSzCnt[i].Val1.Val;
        const int cnt = WccSzCnt[i].Val2.Val;

        // Pack as "size:count;size:count;..."
        if (i > 0) hist << ";";
        hist << sz << ":" << cnt;
    }
    M.component_size_counts = hist.str();

    // ---------------------------------------------------------
    // GET ALL COMPONENTS (for number of components)
    // ---------------------------------------------------------
    TCnComV WCnComV;
    GetWccs(G, WCnComV);

    M.num_components = WCnComV.Len();

    // ---------------------------------------------------------
    // BUILD GRAPH OF THE LARGEST COMPONENT
    // ---------------------------------------------------------

    auto t0 = std::chrono::high_resolution_clock::now();
    PUNGraph GMx = GetMxWcc(G);
    auto t1 = std::chrono::high_resolution_clock::now();

    const double sec = std::chrono::duration<double>(t1 - t0).count();
    M.lcc_extraction_time_sec = sec;
    M.lcc_nodes = GMx->GetNodes();
    M.lcc_edges = GMx->GetEdges();
}

// ---------------------------------------------------------------------

int main(int argc, char* argv[]) {

    if (argc < 2) {
        printf("Usage: %s <com-friendster.top5000.cmty.txt> [output.csv]\n", argv[0]);
        return 1;
    }

    const char* cmtyFile = argv[1];

    // Optional CSV output argument
    std::string csvOut =
        (argc >= 3) ? argv[2] : "friendster_benchmark_results.csv";

    FriendsterRunMetrics M;
    M.dataset = cmtyFile;

    // -----------------------------
    // Load graph
    // -----------------------------
    auto t0 = std::chrono::high_resolution_clock::now();
    long long communities_loaded = 0;
    PUNGraph G = LoadFriendsterGraph(cmtyFile, communities_loaded);
    auto t1 = std::chrono::high_resolution_clock::now();

    const double loadSec = std::chrono::duration<double>(t1 - t0).count();


    M.communities_loaded = communities_loaded;
    M.nodes_total = G->GetNodes();
    M.edges_total = G->GetEdges();
    M.graph_load_time_sec = loadSec;

    // -----------------------------
    // BFS demo
    // -----------------------------
    DemoBfsFriendster(G, M);

    // -----------------------------
    // Connected components + LCC
    // -----------------------------
    GetFriendsterLargestCC(G, M);

    // -----------------------------
    // Save CSV
    // -----------------------------
    AppendFriendsterCSV(
        csvOut,
        M.dataset,
        M.communities_loaded,
        M.nodes_total,
        M.edges_total,
        M.graph_load_time_sec,

        M.bfs_start_node,
        M.bfs_tree_nodes,
        M.bfs_tree_depth,
        M.nodes_at_hop_2,
        M.total_reachable_nodes,
        M.hop_distribution_length,
        M.shortest_path_target,
        M.shortest_path_length,

        M.full_diameter,
        M.effective_diameter,
        M.avg_shortest_path,

        M.num_components,

        M.lcc_nodes,
        M.lcc_edges,
        M.lcc_extraction_time_sec,

        M.component_size_counts
    );

    return 0;
}
