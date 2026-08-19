/*
 * DPCR -- Distributed Probabilistic Clustering Routing Protocol
 * NS3 3.41 simulation entry point
 */

#include "dpcr-routing-protocol.h"
#include "metrics-collector.h"

#include <ns3/core-module.h>
#include <ns3/network-module.h>
#include <ns3/internet-module.h>
#include <ns3/wifi-module.h>
#include <ns3/mobility-module.h>
#include <ns3/applications-module.h>
#include <ns3/aodv-module.h>
#include <ns3/ipv4-routing-helper.h>

#include <cmath>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <map>

using namespace ns3;

// Send-time map: packet UID -> Time (dung boi trace callbacks)
using SendTimeMap = std::map<uint64_t, Time>;

// --- Free functions cho MakeBoundCallback (MakeCallback khong nhan lambda co capture) ---

static void
DpcrTxTrace(Ptr<ns3::dpcr::MetricsCollector> metrics,
            std::shared_ptr<SendTimeMap>      times,
            Ptr<const Packet>                 pkt)
{
    metrics->OnDataSent();
    (*times)[pkt->GetUid()] = Simulator::Now();
}

static void
DpcrRxTrace(Ptr<ns3::dpcr::MetricsCollector> metrics,
            std::shared_ptr<SendTimeMap>      times,
            Ptr<const Packet>                 pkt)
{
    auto it = times->find(pkt->GetUid());
    Time st = (it != times->end()) ? it->second : Simulator::Now();
    metrics->OnDataReceived(st);
    if (it != times->end())
        times->erase(it);
}

// --- DpcrExample class ---

class DpcrExample
{
  public:
    DpcrExample();
    bool Configure(int argc, char** argv);
    void Run();
    void Report(std::ostream& os);

  private:
    uint32_t    m_size{20};
    double      m_totalTime{100.0};
    double      m_pGO{0.3};
    double      m_tCycle{30.0};
    bool        m_pcap{false};
    bool        m_printRoutes{false};
    bool        m_compareAodv{false};
    std::string m_mobility{"constant"};
    double      m_area{0.0};   ///< Canh vung waypoint (m), 0 = tu tinh theo N

    NodeContainer          m_nodes;
    NetDeviceContainer     m_devices;
    Ipv4InterfaceContainer m_interfaces;
    Ptr<ns3::dpcr::MetricsCollector> m_metrics;
    std::shared_ptr<SendTimeMap>     m_sendTimes;

    void CreateNodes();
    void SetupMobility(NodeContainer& nodes);
    void CreateDevices();
    void InstallInternetStack();
    void InstallApplications();
    void SchedulePositionLog(double intervalS);
};

DpcrExample::DpcrExample()
{
    m_metrics   = CreateObject<ns3::dpcr::MetricsCollector>();
    m_sendTimes = std::make_shared<SendTimeMap>();
}

bool
DpcrExample::Configure(int argc, char** argv)
{
    SeedManager::SetSeed(42);
    CommandLine cmd(__FILE__);
    cmd.AddValue("size",         "Number of nodes",                m_size);
    cmd.AddValue("time",         "Simulation time (s)",            m_totalTime);
    cmd.AddValue("pGO",          "GO probability",                 m_pGO);
    cmd.AddValue("cycle",        "Hard flush cycle (s)",           m_tCycle);
    cmd.AddValue("pcap",         "Enable PCAP trace",              m_pcap);
    cmd.AddValue("printRoutes",  "Print routing tables",           m_printRoutes);
    cmd.AddValue("mobility",     "Mobility model: constant|waypoint", m_mobility);
    cmd.AddValue("compareAodv",  "Run AODV in parallel",           m_compareAodv);
    cmd.AddValue("area",         "Waypoint area side (m), 0=auto", m_area);
    cmd.Parse(argc, argv);
    if (m_size < 2)          { std::cerr << "Error: size must be >= 2\n";              return false; }
    if (m_pGO <= 0.0 || m_pGO >= 1.0) { std::cerr << "Error: pGO in (0,1)\n";        return false; }
    if (m_totalTime <= 0.0)  { std::cerr << "Error: time > 0\n";                      return false; }
    if (m_mobility != "constant" && m_mobility != "waypoint")
                             { std::cerr << "Error: mobility constant|waypoint\n";    return false; }
    return true;
}

void
DpcrExample::SetupMobility(NodeContainer& nodes)
{
    MobilityHelper mobility;
    if (m_mobility == "constant")
    {
        uint32_t cols = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(m_size))));
        mobility.SetPositionAllocator("ns3::GridPositionAllocator",
                                      "MinX",       DoubleValue(0.0),
                                      "MinY",       DoubleValue(0.0),
                                      "DeltaX",     DoubleValue(25.0),
                                      "DeltaY",     DoubleValue(25.0),
                                      "GridWidth",  UintegerValue(cols),
                                      "LayoutType", StringValue("RowFirst"));
        mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    }
    else
    {
        // Tu tinh canh vung neu chua truyen vao:
        // area = N * pi * R^2 / k_neighbors, R=120m, k=12
        // k=12 dam bao do ket noi tot cho giao thuc phan cum
        double side = (m_area > 0.0) ? m_area
                                     : std::sqrt(m_size * M_PI * 120.0 * 120.0 / 12.0);
        std::string xRange = "ns3::UniformRandomVariable[Min=0.0|Max="
                             + std::to_string(side) + "]";
        std::string yRange = xRange;

        // Tao allocator rieng cho initial placement va waypoint destination
        // — phai dung cung 1 allocator duoc cau hinh day du voi range [0,side]
        Ptr<RandomRectanglePositionAllocator> waypointAlloc =
            CreateObject<RandomRectanglePositionAllocator>();
        waypointAlloc->SetAttribute("X", StringValue(xRange));
        waypointAlloc->SetAttribute("Y", StringValue(yRange));

        mobility.SetPositionAllocator(waypointAlloc);
        mobility.SetMobilityModel("ns3::RandomWaypointMobilityModel",
                                  "Speed", StringValue("ns3::ConstantRandomVariable[Constant=20.0]"),
                                  "Pause", StringValue("ns3::ConstantRandomVariable[Constant=0.0]"),
                                  "PositionAllocator",
                                  PointerValue(waypointAlloc));

        NS_LOG_UNCOND("SetupMobility: waypoint area=" << side << "x" << side << "m"
                      << "  nodes=" << m_size);
    }
    mobility.Install(nodes);
}

void
DpcrExample::CreateNodes()
{
    m_nodes.Create(m_size);
    for (uint32_t i = 0; i < m_size; ++i)
        Names::Add("node-" + std::to_string(i), m_nodes.Get(i));
    SetupMobility(m_nodes);
}

void
DpcrExample::CreateDevices()
{
    YansWifiChannelHelper channel = YansWifiChannelHelper::Default();
    YansWifiPhyHelper     phy;
    phy.SetChannel(channel.Create());
    WifiMacHelper mac;
    mac.SetType("ns3::AdhocWifiMac");
    WifiHelper wifi;
    wifi.SetStandard(WIFI_STANDARD_80211a);
    wifi.SetRemoteStationManager("ns3::ConstantRateWifiManager",
                                 "DataMode",    StringValue("OfdmRate6Mbps"),
                                 "ControlMode", StringValue("OfdmRate6Mbps"));
    m_devices = wifi.Install(phy, mac, m_nodes);
    if (m_pcap)
        phy.EnablePcapAll("dpcr");
}

void
DpcrExample::InstallInternetStack()
{
    ns3::dpcr::DpcrHelper dpcrHelper;
    dpcrHelper.Set("P_GO",    DoubleValue(m_pGO));
    dpcrHelper.Set("T_Cycle", TimeValue(Seconds(m_tCycle)));
    InternetStackHelper internet;
    internet.SetRoutingHelper(dpcrHelper);
    internet.Install(m_nodes);
    for (uint32_t i = 0; i < m_nodes.GetN(); ++i)
    {
        Ptr<ns3::Ipv4> ipv4p = m_nodes.Get(i)->GetObject<ns3::Ipv4>();
        if (ipv4p)
        {
            Ptr<ns3::dpcr::DpcrProtocol> dpcr =
                DynamicCast<ns3::dpcr::DpcrProtocol>(ipv4p->GetRoutingProtocol());
            if (dpcr)
                dpcr->SetMetrics(m_metrics);
        }
    }
    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.0.0.0", "255.0.0.0");
    m_interfaces = ipv4.Assign(m_devices);
    if (m_printRoutes)
    {
        AsciiTraceHelper ascii;
        ascii.CreateFileStream("dpcr.cluster");
        Ipv4RoutingHelper::PrintRoutingTableAllAt(Seconds(1.0), ascii.CreateFileStream("dpcr.routes"));
        for (double t = 1.0 + m_tCycle; t < m_totalTime; t += m_tCycle)
            Ipv4RoutingHelper::PrintRoutingTableAllAt(Seconds(t), ascii.CreateFileStream("dpcr.routes"));
    }
    if (m_compareAodv)
    {
        NodeContainer aodvNodes;
        aodvNodes.Create(m_size);
        SetupMobility(aodvNodes);
        YansWifiChannelHelper ac = YansWifiChannelHelper::Default();
        YansWifiPhyHelper ap; ap.SetChannel(ac.Create());
        WifiMacHelper am; am.SetType("ns3::AdhocWifiMac");
        WifiHelper aw; aw.SetStandard(WIFI_STANDARD_80211a);
        aw.SetRemoteStationManager("ns3::ConstantRateWifiManager",
                                   "DataMode",    StringValue("OfdmRate6Mbps"),
                                   "ControlMode", StringValue("OfdmRate6Mbps"));
        NetDeviceContainer ad = aw.Install(ap, am, aodvNodes);
        AodvHelper aodvHelper;
        InternetStackHelper ai; ai.SetRoutingHelper(aodvHelper); ai.Install(aodvNodes);
        Ipv4AddressHelper aip; aip.SetBase("10.1.0.0", "255.255.0.0"); aip.Assign(ad);
    }
}

void
DpcrExample::InstallApplications()
{
    uint16_t port = 9;

    // UDP Echo Server tren node cuoi
    UdpEchoServerHelper echoServer(port);
    ApplicationContainer serverApps = echoServer.Install(m_nodes.Get(m_size - 1));
    serverApps.Start(Seconds(0.0));
    serverApps.Stop(Seconds(m_totalTime));

    // UDP Echo Client: node-0 -> node cuoi, 1 goi/s, bat dau t=0.5s (sau cluster setup)
    UdpEchoClientHelper echoClient(m_interfaces.GetAddress(m_size - 1), port);
    echoClient.SetAttribute("MaxPackets", UintegerValue(1000000));
    echoClient.SetAttribute("Interval",   TimeValue(Seconds(1.0)));
    echoClient.SetAttribute("PacketSize", UintegerValue(64));
    ApplicationContainer clientApps = echoClient.Install(m_nodes.Get(0));
    clientApps.Start(Seconds(0.2));  // 30ms sau T_setup=170ms
    clientApps.Stop(Seconds(m_totalTime));

    // Metrics hooks tai tang application (dung MakeBoundCallback + free functions)
    Ptr<UdpEchoClient> udpClient = DynamicCast<UdpEchoClient>(clientApps.Get(0));
    if (udpClient)
    {
        // Tx: dem goi gui + luu timestamp
        udpClient->TraceConnectWithoutContext(
            "Tx", MakeBoundCallback(&DpcrTxTrace, m_metrics, m_sendTimes));
        // Rx: dem goi nhan + tinh E2E delay
        udpClient->TraceConnectWithoutContext(
            "Rx", MakeBoundCallback(&DpcrRxTrace, m_metrics, m_sendTimes));
    }

    // Di chuyen node giua ra xa tai t = totalTime/3 (trigger Local Repair)
    double   moveTime = m_totalTime / 3.0;
    uint32_t moverIdx = m_size / 2;
    Ptr<OutputStreamWrapper> repairLog =
        Create<OutputStreamWrapper>("dpcr-repair.log", std::ios::out);
    Simulator::Schedule(
        Seconds(moveTime),
        [this, moverIdx, repairLog]() {
            Ptr<MobilityModel> mob = m_nodes.Get(moverIdx)->GetObject<MobilityModel>();
            if (mob) mob->SetPosition(Vector(10000.0, 10000.0, 0.0));
            *repairLog->GetStream()
                << "node-" << moverIdx
                << " moved out of coverage at t=" << Simulator::Now().GetSeconds() << "s\n";
        });
}

// ─── SchedulePositionLog() ───────────────────────────────────────────────────
// Ghi vi tri tat ca node ra stderr theo dinh ky.
// Format: +{time}s -1 POS node={idx} x={x:.3f} y={y:.3f}
// Visualizer se parse dong nay de ve node di chuyen theo thoi gian.

void
DpcrExample::SchedulePositionLog(double intervalS)
{
    double now = Simulator::Now().GetSeconds();
    for (uint32_t i = 0; i < m_nodes.GetN(); ++i)
    {
        Ptr<MobilityModel> mob = m_nodes.Get(i)->GetObject<MobilityModel>();
        if (!mob) continue;
        Vector p = mob->GetPosition();
        std::cerr << "+" << std::fixed << std::setprecision(9)
                  << now << "s -1 POS"
                  << " node=" << i
                  << " x=" << std::setprecision(3) << p.x
                  << " y=" << p.y
                  << "\n";
    }
    // Lap lich lan ke tiep neu chua het simulation
    if (now + intervalS < m_totalTime)
    {
        Simulator::Schedule(
            Seconds(intervalS),
            &DpcrExample::SchedulePositionLog, this, intervalS);
    }
}

void
DpcrExample::Run()
{
    CreateNodes();
    CreateDevices();
    InstallInternetStack();
    InstallApplications();
    SchedulePositionLog(0.5);   // log vi tri moi 0.5s
    Simulator::Stop(Seconds(m_totalTime));
    Simulator::Run();
    Simulator::Destroy();
}

void
DpcrExample::Report(std::ostream& os)
{
    m_metrics->PrintSummary(os);
    m_metrics->ExportCsv("dpcr-metrics.csv");
}

int
main(int argc, char* argv[])
{
    DpcrExample example;
    if (!example.Configure(argc, argv))
        return 1;
    example.Run();
    example.Report(std::cout);
    return 0;
}
