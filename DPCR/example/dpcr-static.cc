/*
 * DPCR -- Distributed Probabilistic Clustering Routing Protocol
 * NS3 3.41 simulation entry point — Static Grid Topology
 *
 * Kich ban kiem tra tinh: node duoc dat deu tren luoi rows x cols.
 * Moi node dinh ky gui 1 goi moi 1 giay den 1 dst RANDOM trong mang
 * (khac chinh no). Moi node deu lang nghe va nhan goi.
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
#include <ns3/flow-monitor-module.h>

#include <cmath>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <vector>

using namespace ns3;

// ---------------------------------------------------------------------------
// Ung dung gui UDP den dst random moi giay
// ---------------------------------------------------------------------------
class RandomDstSender : public Application
{
  public:
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("RandomDstSender")
            .SetParent<Application>()
            .SetGroupName("Applications")
            .AddConstructor<RandomDstSender>();
        return tid;
    }

    RandomDstSender() : m_socket(nullptr), m_pktSize(64), m_interval(1.0) {}
    ~RandomDstSender() override {}

    /// Goi truoc khi Start() -- truyen danh sach dia chi tat ca node khac
    void Setup(uint16_t port, const std::vector<Ipv4Address>& allAddrs,
               uint32_t myIdx, uint32_t pktSize, double interval)
    {
        m_port     = port;
        m_addrs    = allAddrs;   // tat ca dia chi (ke ca chinh no)
        m_myIdx    = myIdx;
        m_pktSize  = pktSize;
        m_interval = interval;
    }

  private:
    void StartApplication() override
    {
        // RNG chon dst (stream = myIdx + 1000)
        m_rng = CreateObject<UniformRandomVariable>();
        m_rng->SetAttribute("Min", DoubleValue(0.0));
        m_rng->SetAttribute("Max", DoubleValue(static_cast<double>(m_addrs.size() - 1)));
        m_rng->SetStream(static_cast<int64_t>(m_myIdx) + 1000);

        // RNG jitter khoi dong [0, interval) de cac node khong gui dong thoi
        Ptr<UniformRandomVariable> jitterRng = CreateObject<UniformRandomVariable>();
        jitterRng->SetAttribute("Min", DoubleValue(0.0));
        jitterRng->SetAttribute("Max", DoubleValue(m_interval));
        jitterRng->SetStream(static_cast<int64_t>(m_myIdx) + 3000);
        double jitter = jitterRng->GetValue();

        m_socket = Socket::CreateSocket(GetNode(),
                                        UdpSocketFactory::GetTypeId());
        m_socket->Bind();
        m_sendEvent = Simulator::Schedule(Seconds(jitter),
                                          &RandomDstSender::SendPacket, this);
    }

    void StopApplication() override
    {
        if (m_sendEvent.IsRunning())
            m_sendEvent.Cancel();
        if (m_socket)
        {
            m_socket->Close();
            m_socket = nullptr;
        }
    }

    void SendPacket()
    {
        // Chon dst ngau nhien, bo qua chinh no
        uint32_t dstIdx;
        do {
            dstIdx = static_cast<uint32_t>(m_rng->GetInteger(0, m_addrs.size() - 1));
        } while (dstIdx == m_myIdx);

        Ipv4Address dstAddr = m_addrs[dstIdx];
        m_socket->Connect(InetSocketAddress(dstAddr, m_port));

        Ptr<Packet> pkt = Create<Packet>(m_pktSize);
        m_socket->Send(pkt);

        // Ghi log chi cac chuyen gui dau (debug nhe)
        // NS_LOG_UNCOND("node-" << m_myIdx << " -> node-" << dstIdx
        //               << " (" << dstAddr << ") t=" << Simulator::Now().GetSeconds());

        m_sendEvent = Simulator::Schedule(Seconds(m_interval),
                                          &RandomDstSender::SendPacket, this);
    }

    Ptr<Socket>             m_socket;
    std::vector<Ipv4Address> m_addrs;
    uint32_t                m_myIdx{0};
    uint16_t                m_port{9};
    uint32_t                m_pktSize;
    double                  m_interval;
    EventId                 m_sendEvent;
    Ptr<UniformRandomVariable> m_rng;
};

NS_OBJECT_ENSURE_REGISTERED(RandomDstSender);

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
    uint32_t m_rows{3};
    uint32_t m_cols{3};
    double   m_spacing{4.0};
    double   m_radioRange{5.0};
    double   m_totalTime{60.0};
    double   m_pGO{0.3};
    double   m_tCycle{10.0};
    double   m_interval{1.0};    ///< 1 goi moi giay
    uint32_t m_pktSize{64};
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
    cmd.AddValue("rows",    "So hang luoi",                 m_rows);
    cmd.AddValue("cols",    "So cot luoi",                  m_cols);
    cmd.AddValue("spacing", "Khoang cach node lien ke (m)", m_spacing);
    cmd.AddValue("radio",   "Ban kinh phu song (m)",        m_radioRange);
    cmd.AddValue("time",    "Thoi gian mo phong (s)",       m_totalTime);
    cmd.AddValue("pGO",     "Xac suat GO",                  m_pGO);
    cmd.AddValue("cycle",   "Chu ky Hard Flush (s)",        m_tCycle);
    cmd.AddValue("interval","Khoang thoi gian gui goi (s)", m_interval);
    cmd.AddValue("pktSize", "Kich thuoc goi (bytes)",       m_pktSize);
    cmd.AddValue("pcap",    "Bat ghi PCAP",                 m_pcap);
    cmd.AddValue("printRoutes", "In routing table",         m_printRoutes);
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
                  << " interval=" << m_interval << "s"
                  << " time=" << m_totalTime << "s");
    NS_LOG_UNCOND("  Traffic: ALL nodes -> random dst, 1 pkt every "
                  << m_interval << "s");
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
            Seconds(1.0), ascii.CreateFileStream("dpcr-grid.routes"));
    }
}

void
DpcrGridExample::InstallApplications()
{
    const uint16_t port      = 9;
    const double   startTime = 0.5; // sau T_setup xong (~170ms)
    const double   stopTime  = m_totalTime - 10.0; // du thoi gian deliver goi cuoi

    uint32_t n = m_nodes.GetN();

    // Thu thap dia chi tat ca node
    std::vector<Ipv4Address> allAddrs;
    allAddrs.reserve(n);
    for (uint32_t i = 0; i < n; ++i)
        allAddrs.push_back(m_interfaces.GetAddress(i));

    // Moi node: 1 PacketSink nhan + 1 RandomDstSender gui
    PacketSinkHelper sink("ns3::UdpSocketFactory",
                          InetSocketAddress(Ipv4Address::GetAny(), port));

    for (uint32_t i = 0; i < n; ++i)
    {
        // --- Sink ---
        ApplicationContainer sinkApp = sink.Install(m_nodes.Get(i));
        sinkApp.Start(Seconds(0.0));
        sinkApp.Stop(Seconds(m_totalTime));

        // --- Sender ---
        Ptr<RandomDstSender> sender = CreateObject<RandomDstSender>();
        sender->Setup(port, allAddrs, i, m_pktSize, m_interval);
        m_nodes.Get(i)->AddApplication(sender);
        sender->SetStartTime(Seconds(startTime));
        sender->SetStopTime(Seconds(stopTime));
    }

    NS_LOG_UNCOND("Applications: " << n << " nodes, each sends 1 pkt every "
                  << m_interval << "s to a random dst"
                  << " [t=" << startTime << "s .. " << stopTime << "s]");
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
            line << std::setw(4) << idx;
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

    FlowMonitorHelper flowmon;
    Ptr<FlowMonitor> monitor = flowmon.InstallAll();

    Simulator::Stop(Seconds(m_totalTime));
    Simulator::Run();

    monitor->CheckForLostPackets();
    std::map<FlowId, FlowMonitor::FlowStats> stats = monitor->GetFlowStats();
    uint64_t txPackets = 0;
    uint64_t rxPackets = 0;
    double totalDelayMs = 0.0;
    for (auto const& stat : stats) {
        txPackets += stat.second.txPackets;
        rxPackets += stat.second.rxPackets;
        totalDelayMs += stat.second.delaySum.GetMilliSeconds();
    }
    double pdr = (txPackets > 0) ? ((double)rxPackets / txPackets * 100.0) : 0.0;
    double avgDelay = (rxPackets > 0) ? (totalDelayMs / rxPackets) : 0.0;

    std::cout << "\n=== FlowMonitor Data Metrics ===\n";
    std::cout << "  Data Packets Sent:       " << txPackets << "\n";
    std::cout << "  Data Packets Received:   " << rxPackets << "\n";
    std::cout << "  Data PDR (%):            " << std::fixed << std::setprecision(2) << pdr << "\n";
    std::cout << "  Avg E2E Delay (ms):      " << std::fixed << std::setprecision(3) << avgDelay << "\n\n";

    monitor->SerializeToXmlFile("dpcr-static-flowmon.xml", true, true);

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
