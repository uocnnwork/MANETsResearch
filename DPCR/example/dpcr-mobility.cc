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
#include <vector>

using namespace ns3;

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

    void CreateNodes();
    void CreateDevices();
    void InstallInternetStack();
    void InstallApplications();
    void SchedulePositionLog(double intervalS);
};

DpcrExample::DpcrExample()
{
    m_metrics = CreateObject<ns3::dpcr::MetricsCollector>();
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
    const uint16_t port      = 9;
    const double   startTime = 0.5;  // sau T_setup = 170ms
    const uint32_t pktSize   = 64;   // bytes
    const double   interval  = 5.0;  // ~1 goi moi 5s

    // PacketSink tren dst node — nhan goi, khong reply
    uint32_t    srcIdx  = 0;
    uint32_t    dstIdx  = m_size - 1;
    Ipv4Address dstAddr = m_interfaces.GetAddress(dstIdx);

    PacketSinkHelper sink("ns3::UdpSocketFactory",
                          InetSocketAddress(Ipv4Address::GetAny(), port));
    ApplicationContainer sinkApp = sink.Install(m_nodes.Get(dstIdx));
    sinkApp.Start(Seconds(0.0));
    sinkApp.Stop(Seconds(m_totalTime));

    // OnOffApplication tren src — gui lien tuc, ~1 goi moi interval(s)
    double      dataRateBps = (pktSize * 8.0) / interval;
    std::string dataRateStr = std::to_string(static_cast<uint64_t>(dataRateBps)) + "bps";

    OnOffHelper onoff("ns3::UdpSocketFactory",
                      InetSocketAddress(dstAddr, port));
    onoff.SetAttribute("DataRate",   StringValue(dataRateStr));
    onoff.SetAttribute("PacketSize", UintegerValue(pktSize));
    onoff.SetAttribute("OnTime",     StringValue("ns3::ConstantRandomVariable[Constant=1]"));
    onoff.SetAttribute("OffTime",    StringValue("ns3::ConstantRandomVariable[Constant=0]"));

    ApplicationContainer srcApp = onoff.Install(m_nodes.Get(srcIdx));
    srcApp.Start(Seconds(startTime));
    // Dừng sinh packet 5s trước khi simulation kết thúc để các gói cuối
    // có đủ thời gian được routing và deliver trước khi đo metric.
    srcApp.Stop(Seconds(m_totalTime - 5.0));

    NS_LOG_UNCOND("Traffic: node-" << srcIdx << " -> node-" << dstIdx
                  << " (" << dstAddr << ")"
                  << " pktSize=" << pktSize << "B"
                  << " interval~" << interval << "s (one-way)");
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