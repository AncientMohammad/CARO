#include <omnetpp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

using namespace omnetpp;

namespace {
enum Slice { URLLC = 0, EMBB = 1, MMTC = 2 };
const char *sliceName[] = {"URLLC", "eMBB", "mMTC"};

struct SliceProfile {
    double maxLatencyMs;
    double minBandwidthMbps;
    double minReliability;
    double reqCpu;
    double reqMem;
    double reqBandwidth;
    double baseWeight;
    double minWeight;
};

struct Mec {
    std::string name;
    double totalCpu, totalMem, totalBw;
    double freeCpu, freeMem, freeBw;
    double measuredLoad = 0.0;
    double predictedLoad = 0.0;
    // Candidate route measurements from the gNB to this MEC.
    std::array<double,3> pathLatencyMs;
    std::array<double,3> pathBandwidthMbps;
    std::array<double,3> pathReliability;
};

struct Request {
    int id;
    int slice;
    int mec;
    double cpu, mem, bw;
    simtime_t finishAt;
};

struct SliceStats {
    long generated = 0;
    long admitted = 0;
    long rejected = 0;
    long completed = 0;
    double latencySumMs = 0.0;
    double throughputMbps = 0.0;
    double delivered = 0.0;
    double sent = 0.0;
};

inline double clamp01(double x) { return std::max(0.001, std::min(1.0, x)); }
}

class CAROSim : public cSimpleModule {
  private:
    cMessage *tick = nullptr;
    std::ofstream csv;
    bool caroMode = true;
    double duration = 80.0;
    double interval = 1.0;
    int nextRequestId = 0;
    std::vector<Mec> mecs;
    std::vector<Request> active;
    std::array<SliceProfile,3> profile;
    std::array<double,3> weights{};
    std::array<double,3> allocations{};
    std::array<double,3> sliceUsedCpu{};
    std::array<double,3> sliceUsedMem{};
    std::array<double,3> sliceUsedBw{};
    std::array<SliceStats,3> stats;
    long totalGenerated = 0, totalAdmitted = 0, totalRejected = 0;
    double totalLatencyMs = 0.0;
    double totalThroughputMbps = 0.0;
    double energyProxy = 0.0;

  protected:
    virtual void initialize() override;
    virtual void handleMessage(cMessage *msg) override;
    virtual void finish() override;

  private:
    void configureProfiles();
    void configureMecs();
    void generateRequests();
    int algorithm1AssignSlice(int appClass) const;
    void algorithm2UpdateWeightsAndShares();
    int algorithm3SelectMec(int slice, const Request& req);
    int selectPath(int slice, int mecIndex) const;
    void completeFinishedRequests();
    void writeMetrics();
    double uniform(double lo, double hi);
};

Define_Module(CAROSim);

void CAROSim::configureProfiles() {
    // Paper-inspired service profiles. Values not explicitly specified in the
    // paper's parameter table are declared modelling assumptions in README.md.
    profile[URLLC] = {1.0, 5.0, 0.990, 2.0, 1.0, 2.0, 2.0, 0.20};
    profile[EMBB]  = {100.0, 40.0, 0.950, 4.0, 2.0, 15.0, 1.5, 0.20};
    profile[MMTC]  = {1000.0, 0.2, 0.995, 0.5, 0.5, 0.2, 1.0, 0.15};
    for (int s=0; s<3; ++s) weights[s] = profile[s].baseWeight;
}

void CAROSim::configureMecs() {
    mecs.clear();
    // Four MEC hosts, matching the paper's testbed count. Capacities and
    // link metrics form a controlled reproducible virtual topology.
    const double cpu[4] = {32, 28, 36, 24};
    const double mem[4] = {32, 24, 32, 20};
    const double bw[4]  = {100, 120, 90, 110};
    const double lat[4][3] = {{0.35,0.80,1.10},{0.55,0.40,0.95},{0.80,0.65,0.45},{1.20,0.85,0.55}};
    const double pdr[4][3] = {{0.982,0.955,0.999},{0.970,0.992,0.985},{0.980,0.965,0.997},{0.975,0.982,0.994}};
    const double bwFactor[4][3] = {{0.55,0.95,0.72},{0.90,0.60,0.82},{0.65,0.98,0.75},{0.80,0.70,0.99}};
    for (int i=0; i<4; ++i) {
        Mec m;
        m.name = "MEC" + std::to_string(i+1);
        m.totalCpu = m.freeCpu = cpu[i];
        m.totalMem = m.freeMem = mem[i];
        m.totalBw = m.freeBw = bw[i];
        for (int p=0; p<3; ++p) {
            // Three candidate transport paths per MEC. The values model
            // route-level latency, bottleneck bandwidth and packet delivery ratio.
            m.pathLatencyMs[p] = lat[i][p];
            m.pathBandwidthMbps[p] = bw[i] * bwFactor[i][p];
            m.pathReliability[p] = pdr[i][p];
        }
        mecs.push_back(m);
    }
}

double CAROSim::uniform(double lo, double hi) {
    return lo + (hi-lo) * (double)intrand(1000000) / 999999.0;
}

void CAROSim::initialize() {
    caroMode = (par("mode").stdstringValue() == "caro");
    duration = par("simDuration").doubleValue();
    interval = par("controlInterval").doubleValue();
    configureProfiles();
    configureMecs();

    const char *path = par("outputFile").stringValue();
    csv.open(path);
    if (!csv.is_open()) throw cRuntimeError("Cannot open output CSV: %s", path);
    csv << "time_s,mode,generated,admitted,rejected,acceptance_ratio,avg_latency_ms,throughput_mbps,"
           "urlcc_weight,embb_weight,mmtc_weight,urlcc_share,embb_share,mmtc_share,"
           "mec1_load,mec2_load,mec3_load,mec4_load,energy_proxy\n";

    tick = new cMessage("controlTick");
    scheduleAt(simTime() + interval, tick);
}

// Algorithm 1, Phase 1: infer a slice from application/QoS class.
// appClass 0/1/2 is generated as URLLC/eMBB/mMTC workload respectively.
int CAROSim::algorithm1AssignSlice(int appClass) const {
    return std::max(0, std::min(2, appClass));
}

// Algorithm 2: condition-driven weight scaling followed by proportional
// resource sharing. Scaling factors are bounded and weights retain minima.
void CAROSim::algorithm2UpdateWeightsAndShares() {
    double util[3] = {0,0,0};
    for (int s=0; s<3; ++s) {
        const double budget = std::max(1.0, allocations[s] * 420.0);
        util[s] = std::min(1.0, sliceUsedBw[s] / budget);
    }
    if (caroMode) {
        for (int s=0; s<3; ++s) {
            double lambda = 1.0;
            if (s == URLLC && stats[s].latencySumMs > 0) {
                const double avg = stats[s].latencySumMs / std::max(1L, stats[s].admitted);
                if (avg > profile[s].maxLatencyMs) lambda += 0.50;
                else if (util[s] < 0.25) lambda -= 0.15;
            }
            if (s == EMBB && util[s] < 0.30) lambda -= 0.20;
            if (s == MMTC) {
                if (util[s] < 0.25) lambda -= 0.15;
                // Low delivery ratio increases mMTC priority.
                if (stats[s].sent > 0 && stats[s].delivered/stats[s].sent < profile[s].minReliability)
                    lambda += 0.35;
            }
            lambda = std::max(0.10, std::min(1.90, lambda));
            weights[s] = std::max(profile[s].minWeight, weights[s] * lambda);
            weights[s] = std::min(2.0, weights[s]);
        }
    } else {
        for (int s=0; s<3; ++s) weights[s] = profile[s].baseWeight;
    }
    const double sumW = weights[0] + weights[1] + weights[2];
    for (int s=0; s<3; ++s) allocations[s] = weights[s] / sumW;
}

// Algorithm 3: resource-feasibility filter then the paper's multi-criteria
// MEC cost. Exponential smoothing uses alpha=0.7; overloaded hosts are penalized.
int CAROSim::algorithm3SelectMec(int slice, const Request& req) {
    // Enforce the current weighted slice resource envelope across the MEC pool.
    // Total pool values are the sum of the four modeled MEC capacities.
    const double cpuPool = 120.0, memPool = 108.0, bwPool = 420.0;
    if (sliceUsedCpu[slice] + req.cpu > allocations[slice]*cpuPool ||
        sliceUsedMem[slice] + req.mem > allocations[slice]*memPool ||
        sliceUsedBw[slice] + req.bw > allocations[slice]*bwPool)
        return -1;
    double minCost = 1e100;
    int selected = -1;
    for (size_t i=0; i<mecs.size(); ++i) {
        Mec& m = mecs[i];
        if (m.freeCpu < req.cpu || m.freeMem < req.mem || m.freeBw < req.bw) continue;
        const double currentLoad = 1.0 - (m.freeCpu/m.totalCpu + m.freeMem/m.totalMem + m.freeBw/m.totalBw)/3.0;
        m.measuredLoad = currentLoad;
        m.predictedLoad = 0.7*currentLoad + 0.3*m.predictedLoad;
        const int path = selectPath(slice, (int)i);
        const double latency = clamp01(m.pathLatencyMs[path] / profile[slice].maxLatencyMs);
        const double bwScore = clamp01(m.freeBw / m.totalBw);
        const double resourceScore = clamp01(0.5*(m.freeCpu/m.totalCpu + m.freeMem/m.totalMem));
        const double reliability = clamp01(m.pathReliability[path]);
        double p1=0.25, p2=0.25, p3=0.25, p4=0.25;
        if (slice == URLLC) { p1=0.45; p2=0.10; p3=0.35; p4=0.10; }
        if (slice == EMBB)  { p1=0.10; p2=0.60; p3=0.20; p4=0.10; }
        if (slice == MMTC)  { p1=0.10; p2=0.10; p3=0.20; p4=0.60; }
        const double penalty = (m.predictedLoad > 0.82) ? 1.0 : 0.0;
        const double cost = p1*latency + p2*(1.0-bwScore) + p3*(1.0-resourceScore)
                          + p4*(1.0-reliability) + 0.20*penalty;
        if (cost < minCost) { minCost = cost; selected = (int)i; }
    }
    return selected;
}

// Slice-aware SDN-inspired route selection: URLLC=min latency,
// eMBB=max bottleneck bandwidth, mMTC=max reliability.
int CAROSim::selectPath(int slice, int mecIndex) const {
    const Mec& m = mecs.at(mecIndex);
    int best = 0;
    for (int p=1; p<3; ++p) {
        if (slice == URLLC && m.pathLatencyMs[p] < m.pathLatencyMs[best]) best = p;
        if (slice == EMBB && m.pathBandwidthMbps[p] > m.pathBandwidthMbps[best]) best = p;
        if (slice == MMTC && m.pathReliability[p] > m.pathReliability[best]) best = p;
    }
    return best;
}

void CAROSim::generateRequests() {
    // Poisson-like burst mix: 1..3 requests per control interval.
    const int count = 1 + intrand(3);
    for (int n=0; n<count; ++n) {
        const int appClass = intrand(3);
        const int s = algorithm1AssignSlice(appClass);
        Request r;
        r.id = nextRequestId++;
        r.slice = s;
        r.mec = -1;
        r.cpu = profile[s].reqCpu * uniform(0.75,1.25);
        r.mem = profile[s].reqMem * uniform(0.75,1.25);
        r.bw = profile[s].reqBandwidth * uniform(0.75,1.25);
        r.finishAt = simTime() + uniform(2.0,8.0);
        stats[s].generated++;
        totalGenerated++;

        int selected = -1;
        if (caroMode) selected = algorithm3SelectMec(s, r);
        else {
            // Static baseline: fixed slice-to-MEC preference with feasibility check.
            const int preferred = (s == URLLC ? 0 : (s == EMBB ? 1 : 2));
            for (int offset=0; offset<(int)mecs.size(); ++offset) {
                int idx = (preferred+offset) % (int)mecs.size();
                if (mecs[idx].freeCpu >= r.cpu && mecs[idx].freeMem >= r.mem && mecs[idx].freeBw >= r.bw) { selected=idx; break; }
            }
        }
        if (selected < 0) {
            stats[s].rejected++; totalRejected++;
            continue;
        }
        r.mec = selected;
        Mec& m = mecs[selected];
        m.freeCpu -= r.cpu; m.freeMem -= r.mem; m.freeBw -= r.bw;
        sliceUsedCpu[s] += r.cpu; sliceUsedMem[s] += r.mem; sliceUsedBw[s] += r.bw;
        const int route = selectPath(s, selected);
        const double routeLatency = m.pathLatencyMs[route];
        const double processingLatency = 0.15 + 0.40*(1.0-m.freeCpu/m.totalCpu);
        const double observedLatency = routeLatency + processingLatency;
        stats[s].latencySumMs += observedLatency;
        stats[s].admitted++; totalAdmitted++;
        stats[s].sent += 100.0;
        stats[s].delivered += 100.0*m.pathReliability[route];
        stats[s].throughputMbps += std::min(r.bw, m.pathBandwidthMbps[route]);
        totalLatencyMs += observedLatency;
        totalThroughputMbps += std::min(r.bw, m.pathBandwidthMbps[route]);
        active.push_back(r);
    }
}

void CAROSim::completeFinishedRequests() {
    for (auto it=active.begin(); it!=active.end();) {
        if (it->finishAt <= simTime()) {
            Mec& m = mecs[it->mec];
            m.freeCpu = std::min(m.totalCpu, m.freeCpu + it->cpu);
            m.freeMem = std::min(m.totalMem, m.freeMem + it->mem);
            m.freeBw = std::min(m.totalBw, m.freeBw + it->bw);
            sliceUsedCpu[it->slice] = std::max(0.0, sliceUsedCpu[it->slice] - it->cpu);
            sliceUsedMem[it->slice] = std::max(0.0, sliceUsedMem[it->slice] - it->mem);
            sliceUsedBw[it->slice] = std::max(0.0, sliceUsedBw[it->slice] - it->bw);
            stats[it->slice].completed++;
            it = active.erase(it);
        } else ++it;
    }
}

void CAROSim::writeMetrics() {
    const double acc = totalGenerated ? (double)totalAdmitted/totalGenerated : 0.0;
    const double avgLat = totalAdmitted ? totalLatencyMs/totalAdmitted : 0.0;
    double avgThr = 0.0;
    for (const Request& r : active) avgThr += r.bw;
    double load[4];
    for (int i=0; i<4; ++i) load[i] = 1.0 - (mecs[i].freeCpu/mecs[i].totalCpu + mecs[i].freeMem/mecs[i].totalMem)/2.0;
    // Energy proxy: normalized sum of active MEC CPU utilization, not measured joules.
    energyProxy = 0.0;
    for (const Mec& m : mecs) energyProxy += 0.15 + 0.85*(1.0-m.freeCpu/m.totalCpu);
    csv << std::fixed << std::setprecision(5) << simTime().dbl() << ',' << (caroMode?"CARO":"Static") << ','
        << totalGenerated << ',' << totalAdmitted << ',' << totalRejected << ',' << acc << ',' << avgLat << ',' << avgThr << ','
        << weights[0] << ',' << weights[1] << ',' << weights[2] << ','
        << allocations[0] << ',' << allocations[1] << ',' << allocations[2] << ','
        << load[0] << ',' << load[1] << ',' << load[2] << ',' << load[3] << ',' << energyProxy << '\n';
    csv.flush();
}

void CAROSim::handleMessage(cMessage *msg) {
    if (msg != tick) { delete msg; return; }
    completeFinishedRequests();
    algorithm2UpdateWeightsAndShares();
    generateRequests();
    writeMetrics();
    if (simTime() + interval <= duration) scheduleAt(simTime()+interval, tick);
}

void CAROSim::finish() {
    if (csv.is_open()) csv.close();
    recordScalar("generated_requests", totalGenerated);
    recordScalar("admitted_requests", totalAdmitted);
    recordScalar("rejected_requests", totalRejected);
    recordScalar("acceptance_ratio", totalGenerated ? (double)totalAdmitted/totalGenerated : 0.0);
    recordScalar("mean_admission_latency_ms", totalAdmitted ? totalLatencyMs/totalAdmitted : 0.0);
    recordScalar("active_mec_energy_proxy", energyProxy);
    cancelAndDelete(tick);
}
