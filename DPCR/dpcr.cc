/*
 * DPCR -- Distributed Probabilistic Clustering Routing Protocol
 * NS3 3.41 simulation entry point
 *
 * Kich ban: n node di chuyen ngau nhien (random waypoint) trong vung x*y,
 * moi node gui 1 goi/s den dest ngau nhien trong mang (tru ban than).
 *
 * Tham so mac dinh:
 *   n=10, v=0.5m/s, r=4m, x=12m, y=12m
 *   T_cycle=30s, pGO=0.3
 */

#include "dpcr-routing-protocol.h"
#include "metrics-collector.h"

#include <ns3/core-module.h>
#include <ns3/network-module.h>
#include <ns3/internet-module.h>
#include <ns3/wifi-module.h>
#include <ns3/mobility-module.h>
#include <ns3/applications-module.h>
#include <ns3/ipv4-routing-helper.h>

#include <cmath>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <map>
#include <vector>

using namespace ns3;

// ---------------------------------------------------------------------------
// Metrics trace helpers
// ---------------------------------------------------------------------------
using SendTimeMap = std::map<uint64_t, Time>;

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

// ---------------------------------------------------------------------------
// DpcrExample
// ---------------------------------------------------------------------------
class DpcrExample
{
  public:
    DpcrExample();
    bool Configure(int argc, char** argv);
    void Run();
    void Report(std::ostream& os);

  private:
    // Tham so kich ban
    uint32_t    m_size{10};        ///< So node
    double      m_totalTime{300.0};///< Thoi gian mo phong (s)
    double      m_pGO{0.3};        ///< Xac suat boc tham GO
    double      m_tCycle{4.0};    ///< Chu ky Hard Flush (s) — ~t_link_avg voi v=0.5m/s r=4m
    double      m_speed{0.5};      ///< Van toc di chuyen (m/s)
    double      m_radioRange{4.0}; ///< Ban kinh phu song (m)
    double      m_areaX{7.0};       ///< Chieu ngang khu vuc (m)
    double      m_areaY{12.0};      ///< Chieu doc khu vuc (m)
    bool        m_pcap{false};
    bool        m_printRoutes{false};

    NodeContainer          m_nodes;
    NetDeviceContainer     m_devices;
    Ipv4InterfaceContainer m_interfaces;
    Ptr<ns3::dpcr::MetricsCollector> m_metrics;
    std::shared_ptr<SendTimeMap>     m_sendTimes;

    void CreateNodes();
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
    SeedManager::SetSeed(12345);
    CommandLine cmd(__FILE__);
    cmd.AddValue("size",    "So node",                          m_size);
    cmd.AddValue("time",    "Thoi gian mo phong (s)",           m_totalTime);
    cmd.AddValue("pGO",     "Xac suat GO",                      m_pGO);
    cmd.AddValue("cycle",   "Chu ky Hard Flush (s)",            m_tCycle);
    cmd.AddValue("speed",   "Van toc di chuyen (m/s)",          m_speed);
    cmd.AddValue("radio",   "Ban kinh phu song (m)",            m_radioRange);
    cmd.AddValue("areaX",   "Chieu ngang khu vuc (m)", m_areaX);
    cmd.AddValue("areaY",   "Chieu doc khu vuc (m)",   m_areaY);
    cmd.AddValue("pcap",    "Bat ghi PCAP",                     m_pcap);
    cmd.AddValue("printRoutes", "In routing table",             m_printRoutes);
    cmd.Parse(argc, argv);

    if (m_size < 2)            { std::cerr << "Error: size >= 2\n";      return false; }
    if (m_pGO <= 0.0 || m_pGO >= 1.0)
                               { std::cerr << "Error: pGO in (0,1)\n";   return false; }
    if (m_totalTime <= 0.0)    { std::cerr << "Error: time > 0\n";       return false; }
    if (m_speed <= 0.0)        { std::cerr << "Error: speed > 0\n";      return false; }
    if (m_radioRange <= 0.0)   { std::cerr << "Error: radio > 0\n";      return false; }

    NS_LOG_UNCOND("Config: n=" << m_size
                  << " v=" << m_speed << "m/s"
                  << " r=" << m_radioRange << "m"
                  << " area=" << m_areaX << "x" << m_areaY << "m"
                  << " T_cycle=" << m_tCycle << "s"
                  << " pGO=" << m_pGO);
    return true;
}

void
DpcrExample::CreateNodes()
{
    m_nodes.Create(m_size);
    for (uint32_t i = 0; i < m_size; ++i)
        Names::Add("node-" + std::to_string(i), m_nodes.Get(i));

    // Random Waypoint Mobility trong vung areaX x areaY
    // Speed: hang so = m_speed, Pause = 0 (di chuyen lien tuc)
    std::string xRange = "ns3::UniformRandomVariable[Min=0.0|Max="
                         + std::to_string(m_areaX) + "]";
    std::string yRange = "ns3::UniformRandomVariable[Min=0.0|Max="
                         + std::to_string(m_areaY) + "]";
    std::string speedStr = "ns3::ConstantRandomVariable[Constant="
                           + std::to_string(m_speed) + "]";

    Ptr<RandomRectanglePositionAllocator> posAlloc =
        CreateObject<RandomRectanglePositionAllocator>();
    posAlloc->SetAttribute("X", StringValue(xRange));
    posAlloc->SetAttribute("Y", StringValue(yRange));

    MobilityHelper mobility;
    mobility.SetPositionAllocator(posAlloc);
    mobility.SetMobilityModel(
        "ns3::RandomWaypointMobilityModel",
        "Speed",            StringValue(speedStr),
        "Pause",            StringValue("ns3::ConstantRandomVariable[Constant=0.0]"),
        "PositionAllocator", PointerValue(posAlloc));
    mobility.Install(m_nodes);
}

void
DpcrExample::CreateDevices()
{
    // Dung LogDistancePropagationLossModel voi exponent=2 (free-space)
    // va dat MaxRange theo m_radioRange de dam bao link cut-off dung.
    YansWifiChannelHelper channel;
    channel.SetPropagationDelay("ns3::ConstantSpeedPropagationDelayModel");
    channel.AddPropagationLoss(
        "ns3::RangePropagationLossModel",
        "MaxRange", DoubleValue(m_radioRange));

    YansWifiPhyHelper phy;
    phy.SetChannel(channel.Create());

    WifiMacHelper mac;
    mac.SetType("ns3::AdhocWifiMac");

    WifiHelper wifi;
    wifi.SetStandard(WIFI_STANDARD_80211b);
    // 1Mbps DSSS -- phu hop voi r=4m (thu cong suat du tai khoang cach ngan)
    wifi.SetRemoteStationManager("ns3::ConstantRateWifiManager",
                                 "DataMode",    StringValue("DsssRate1Mbps"),
                                 "ControlMode", StringValue("DsssRate1Mbps"));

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

    // Wire MetricsCollector
    for (uint32_t i = 0; i < m_nodes.GetN(); ++i)
    {
        Ptr<ns3::Ipv4> ipv4p = m_nodes.Get(i)->GetObject<ns3::Ipv4>();
        if (!ipv4p) continue;
        Ptr<ns3::dpcr::DpcrProtocol> dpcr =
            DynamicCast<ns3::dpcr::DpcrProtocol>(ipv4p->GetRoutingProtocol());
        if (dpcr)
            dpcr->SetMetrics(m_metrics);
    }

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.0.0.0", "255.0.0.0");
    m_interfaces = ipv4.Assign(m_devices);

    if (m_printRoutes)
    {
        AsciiTraceHelper ascii;
        Ipv4RoutingHelper::PrintRoutingTableAllAt(
            Seconds(0.2), ascii.CreateFileStream("dpcr.routes"));
        for (double t = 0.2 + m_tCycle; t < m_totalTime; t += m_tCycle)
            Ipv4RoutingHelper::PrintRoutingTableAllAt(
                Seconds(t), ascii.CreateFileStream("dpcr.routes"));
    }
}

void
DpcrExample::InstallApplications()
{
    // Moi node gui 1 goi/s den 1 dest ngau nhien (tru ban than).
    // Moi node dong thoi la server nhan goi tu cac node khac.
    // Su dung UdpEchoServer + UdpEchoClient:
    //   - moi node i cai UdpEchoServer tren port 9
    //   - moi node i cai UdpEchoClient gui den node j (j chon ngau nhien moi lan)
    // Vi UdpEchoClient co dest co dinh, ta dung OnOffApplication de linh hoat hon.

    const uint16_t port       = 9;
    const double   startTime  = 0.2;   // sau T_setup = 170ms
    const uint32_t pktSize    = 64;    // bytes
    const double   interval   = 1.0;   // 1 goi/s

    // ── Cai UdpEchoServer tren tat ca node ──────────────────────────────────
    UdpEchoServerHelper echoServer(port);
    ApplicationContainer allServers = echoServer.Install(m_nodes);
    allServers.Start(Seconds(0.0));
    allServers.Stop(Seconds(m_totalTime));

    // ── Moi node gui den 1 dest co dinh ngau nhien (chon luc configure) ─────
    // Chon dest ngau nhien: node i -> node j, j != i
    Ptr<UniformRandomVariable> rng = CreateObject<UniformRandomVariable>();
    rng->SetAttribute("Min", DoubleValue(0));
    rng->SetAttribute("Max", DoubleValue(m_size - 1));

    for (uint32_t i = 0; i < m_size; ++i)
    {
        // Chon dest khac i
        uint32_t j;
        do { j = static_cast<uint32_t>(rng->GetInteger(0, m_size - 1)); }
        while (j == i);

        Ipv4Address dstAddr = m_interfaces.GetAddress(j);

        UdpEchoClientHelper echoClient(dstAddr, port);
        echoClient.SetAttribute("MaxPackets", UintegerValue(1000000));
        echoClient.SetAttribute("Interval",   TimeValue(Seconds(interval)));
        echoClient.SetAttribute("PacketSize", UintegerValue(pktSize));

        ApplicationContainer clientApp = echoClient.Install(m_nodes.Get(i));
        // Stagger start time de tranh collision: moi node bat dau sau T_setup + i*0.05s
        double nodeStartTime = startTime + i * 0.05;
        clientApp.Start(Seconds(nodeStartTime));
        clientApp.Stop(Seconds(m_totalTime));

        // Hook metrics
        Ptr<UdpEchoClient> udpClient = DynamicCast<UdpEchoClient>(clientApp.Get(0));
        if (udpClient)
        {
            udpClient->TraceConnectWithoutContext(
                "Tx", MakeBoundCallback(&DpcrTxTrace, m_metrics, m_sendTimes));
            udpClient->TraceConnectWithoutContext(
                "Rx", MakeBoundCallback(&DpcrRxTrace, m_metrics, m_sendTimes));
        }

        NS_LOG_UNCOND("Node " << i << " -> node " << j
                      << " (" << dstAddr << ")");
    }
}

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
                  << " y=" << p.y << "\n";
    }
    if (now + intervalS < m_totalTime)
        Simulator::Schedule(Seconds(intervalS),
                            &DpcrExample::SchedulePositionLog, this, intervalS);
}

void
DpcrExample::Run()
{
    CreateNodes();
    CreateDevices();
    InstallInternetStack();
    InstallApplications();
    SchedulePositionLog(0.5);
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
