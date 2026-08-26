/*
 * DPCR -- Distributed Probabilistic Clustering Routing Protocol
 * NS3 3.41 simulation entry point — Static Grid Topology
 *
 * Kich ban kiem tra tinh: node duoc dat deu tren luoi rows x cols.
 * src = node goc trai-tren (index 0), dst = node goc phai-duoi (index rows*cols-1).
 * Khoang cach giua cac node lien ke = spacing (m), radio range >= spacing de 1-hop.
 * Moi src gui 1 goi moi interval(s) den dst.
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
// DpcrGridExample
// ---------------------------------------------------------------------------
class DpcrGridExample
{
  public:
    DpcrGridExample();
    bool Configure(int argc, char** argv);
    void Run();
    void Report(std::ostream& os);

  private:
    // Tham so luoi
    uint32_t m_rows{3};          ///< So hang luoi
    uint32_t m_cols{3};          ///< So cot luoi
    double   m_spacing{4.0};     ///< Khoang cach giua cac node lien ke (m)
    double   m_radioRange{5.0};  ///< Ban kinh phu song (m) — >= spacing de 1-hop
    double   m_totalTime{60.0};  ///< Thoi gian mo phong (s)
    double   m_pGO{0.3};         ///< Xac suat GO
    double   m_tCycle{10.0};     ///< Chu ky Hard Flush (s) — dai hon vi mang tinh
    double   m_interval{2.0};    ///< Khoang cach giua cac goi (s)
    uint32_t m_pktSize{64};      ///< Kich thuoc goi (bytes)
    bool     m_pcap{false};
    bool     m_printRoutes{false};

    NodeContainer          m_nodes;
    NetDeviceContainer     m_devices;
    Ipv4InterfaceContainer m_interfaces;
    Ptr<ns3::dpcr::MetricsCollector> m_metrics;

    void CreateNodes();
    void CreateDevices();
    void InstallInternetStack();
    void InstallApplications();
    void PrintTopology();
};

DpcrGridExample::DpcrGridExample()
{
    m_metrics = CreateObject<ns3::dpcr::MetricsCollector>();
}

bool
DpcrGridExample::Configure(int argc, char** argv)
{
    SeedManager::SetSeed(12345);
    CommandLine cmd(__FILE__);
    cmd.AddValue("rows",    "So hang luoi",               m_rows);
    cmd.AddValue("cols",    "So cot luoi",                m_cols);
    cmd.AddValue("spacing", "Khoang cach node lien ke (m)", m_spacing);
    cmd.AddValue("radio",   "Ban kinh phu song (m)",      m_radioRange);
    cmd.AddValue("time",    "Thoi gian mo phong (s)",     m_totalTime);
    cmd.AddValue("pGO",     "Xac suat GO",                m_pGO);
    cmd.AddValue("cycle",   "Chu ky Hard Flush (s)",      m_tCycle);
    cmd.AddValue("interval","Khoang cach goi (s)",        m_interval);
    cmd.AddValue("pktSize", "Kich thuoc goi (bytes)",     m_pktSize);
    cmd.AddValue("pcap",    "Bat ghi PCAP",               m_pcap);
    cmd.AddValue("printRoutes", "In routing table",       m_printRoutes);
    cmd.Parse(argc, argv);

    if (m_rows < 1 || m_cols < 1)
    { std::cerr << "Error: rows >= 1, cols >= 1\n"; return false; }
    if (m_rows * m_cols < 2)
    { std::cerr << "Error: rows*cols >= 2\n"; return false; }
    if (m_spacing <= 0.0)
    { std::cerr << "Error: spacing > 0\n"; return false; }
    if (m_radioRange < m_spacing)
        NS_LOG_UNCOND("Warning: radio < spacing, isolated nodes possible");
    if (m_pGO <= 0.0 || m_pGO >= 1.0)
    { std::cerr << "Error: pGO in (0,1)\n"; return false; }
    if (m_totalTime <= 0.0)
    { std::cerr << "Error: time > 0\n"; return false; }

    uint32_t n = m_rows * m_cols;
    NS_LOG_UNCOND("Config [STATIC GRID]: "
                  << m_rows << "x" << m_cols << " = " << n << " nodes"
                  << " spacing=" << m_spacing << "m"
                  << " radio=" << m_radioRange << "m"
                  << " T_cycle=" << m_tCycle << "s"
                  << " pGO=" << m_pGO
                  << " time=" << m_totalTime << "s");
    NS_LOG_UNCOND("  src=node-0 (0,0)  dst=node-" << (n-1)
                  << " (" << (m_cols-1)*m_spacing << "," << (m_rows-1)*m_spacing << ")"
                  << "  diagonal=" << std::fixed << std::setprecision(1)
                  << std::sqrt(std::pow((m_cols-1)*m_spacing,2)
                               + std::pow((m_rows-1)*m_spacing,2)) << "m"
                  << "  min-hops=" << (m_rows-1)+(m_cols-1));
    return true;
}

void
DpcrGridExample::CreateNodes()
{
    uint32_t n = m_rows * m_cols;
    m_nodes.Create(n);
    for (uint32_t i = 0; i < n; ++i)
    {
        uint32_t r = i / m_cols;
        uint32_t c = i % m_cols;
        Names::Add("node-" + std::to_string(i), m_nodes.Get(i));
        // Dat vi tri co dinh — ConstantPositionMobilityModel
        Ptr<ConstantPositionMobilityModel> mob =
            CreateObject<ConstantPositionMobilityModel>();
        mob->SetPosition(Vector(c * m_spacing, r * m_spacing, 0.0));
        m_nodes.Get(i)->AggregateObject(mob);
    }
}

void
DpcrGridExample::CreateDevices()
{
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
    wifi.SetRemoteStationManager("ns3::ConstantRateWifiManager",
                                 "DataMode",    StringValue("DsssRate1Mbps"),
                                 "ControlMode", StringValue("DsssRate1Mbps"));

    m_devices = wifi.Install(phy, mac, m_nodes);

    if (m_pcap)
        phy.EnablePcapAll("dpcr-grid");
}

void
DpcrGridExample::InstallInternetStack()
{
    ns3::dpcr::DpcrHelper dpcrHelper;
    dpcrHelper.Set("P_GO",    DoubleValue(m_pGO));
    dpcrHelper.Set("T_Cycle", TimeValue(Seconds(m_tCycle)));

    InternetStackHelper internet;
    internet.SetRoutingHelper(dpcrHelper);
    internet.Install(m_nodes);

    // Wire MetricsCollector vao tung node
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
            Seconds(1.0), ascii.CreateFileStream("dpcr-grid.routes"));
    }
}

void
DpcrGridExample::InstallApplications()
{
    const uint16_t port      = 9;
    const double   startTime = 0.5; // sau T_setup xong (~170ms)

    // PacketSink tren dst node — nhan goi, khong reply
    uint32_t    srcIdx  = 0;
    uint32_t    dstIdx  = m_nodes.GetN() - 1;
    Ipv4Address dstAddr = m_interfaces.GetAddress(dstIdx);

    PacketSinkHelper sink("ns3::UdpSocketFactory",
                          InetSocketAddress(Ipv4Address::GetAny(), port));
    ApplicationContainer sinkApp = sink.Install(m_nodes.Get(dstIdx));
    sinkApp.Start(Seconds(0.0));
    sinkApp.Stop(Seconds(m_totalTime));

    // OnOffApplication tren src node — gui lien tuc voi toc do co dinh
    // DataRate = pktSize * 8 / interval (bits/s) de xap xi 1 goi moi interval(s)
    double      dataRateBps = (m_pktSize * 8.0) / m_interval;
    std::string dataRateStr = std::to_string(static_cast<uint64_t>(dataRateBps)) + "bps";

    OnOffHelper onoff("ns3::UdpSocketFactory",
                      InetSocketAddress(dstAddr, port));
    onoff.SetAttribute("DataRate",       StringValue(dataRateStr));
    onoff.SetAttribute("PacketSize",     UintegerValue(m_pktSize));
    onoff.SetAttribute("OnTime",         StringValue("ns3::ConstantRandomVariable[Constant=1]"));
    onoff.SetAttribute("OffTime",        StringValue("ns3::ConstantRandomVariable[Constant=0]"));

    ApplicationContainer srcApp = onoff.Install(m_nodes.Get(srcIdx));
    srcApp.Start(Seconds(startTime));
    // Dừng sinh packet 10s trước khi simulation kết thúc để các gói cuối
    // có đủ thời gian được routing và deliver trước khi đo metric.
    srcApp.Stop(Seconds(m_totalTime - 10.0));

    NS_LOG_UNCOND("Traffic: node-" << srcIdx
                  << " (10.0.0." << (srcIdx + 1) << ")"
                  << " -> node-" << dstIdx
                  << " (" << dstAddr << ")"
                  << " pktSize=" << m_pktSize << "B"
                  << " interval~" << m_interval << "s (one-way)");
}

void
DpcrGridExample::PrintTopology()
{
    NS_LOG_UNCOND("\nGrid topology (" << m_rows << "x" << m_cols << "):");
    for (uint32_t r = 0; r < m_rows; ++r)
    {
        std::ostringstream line;
        for (uint32_t c = 0; c < m_cols; ++c)
        {
            uint32_t idx = r * m_cols + c;
            if (idx == 0)
                line << "[SRC] ";
            else if (idx == m_rows * m_cols - 1)
                line << "[DST] ";
            else
                line << std::setw(2) << idx << "    ";
        }
        NS_LOG_UNCOND(line.str());
    }
    NS_LOG_UNCOND("");
}

void
DpcrGridExample::Run()
{
    CreateNodes();
    CreateDevices();
    InstallInternetStack();
    InstallApplications();
    PrintTopology();
    Simulator::Stop(Seconds(m_totalTime));
    Simulator::Run();
    Simulator::Destroy();
}

void
DpcrGridExample::Report(std::ostream& os)
{
    m_metrics->PrintSummary(os);
    m_metrics->ExportCsv("dpcr-grid-metrics.csv");
}

int
main(int argc, char* argv[])
{
    DpcrGridExample example;
    if (!example.Configure(argc, argv))
        return 1;
    example.Run();
    example.Report(std::cout);
    return 0;
}
