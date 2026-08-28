/*
 * DPCR -- Distributed Probabilistic Clustering Routing Protocol
 * NS3 3.41 simulation entry point — Random Mobility Topology
 *
 * Kich ban:
 *   - n node di chuyen theo Random Waypoint trong vung areaX x areaY (m).
 *   - Toc do co dinh = speed (m/s), waypoint random, pause = 0.
 *   - Moi node dinh ky gui 1 goi moi interval(s) den 1 dst RANDOM trong mang
 *     (khac chinh no). Moi node deu lang nghe va nhan goi.
 *   - Mobility hoan toan co lap voi lop mang — routing chi biet vi tri qua
 *     beacon, khong can biet model di chuyen.
 *
 * Tham so mac dinh:
 *   n=10, speed=0.5m/s, radio=4m, area=20x20m
 *   T_cycle=4s, pGO=0.3, interval=1s
 */

#include "ns3/aodv-module.h"
#include "ns3/aodv-packet.h"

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
// Moi node co 1 instance, chon lai dst moi lan gui.
// ---------------------------------------------------------------------------
class RandomDstSender : public Application
{
  public:
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("RandomDstSenderMob")
            .SetParent<Application>()
            .SetGroupName("Applications")
            .AddConstructor<RandomDstSender>();
        return tid;
    }

    RandomDstSender() : m_socket(nullptr), m_pktSize(64), m_interval(1.0) {}
    ~RandomDstSender() override {}

    void Setup(uint16_t port, const std::vector<Ipv4Address>& allAddrs,
               uint32_t myIdx, uint32_t pktSize, double interval)
    {
        m_port     = port;
        m_addrs    = allAddrs;
        m_myIdx    = myIdx;
        m_pktSize  = pktSize;
        m_interval = interval;
    }

  private:
    void StartApplication() override
    {
        // RNG chon dst (stream = myIdx + 2000)
        m_rng = CreateObject<UniformRandomVariable>();
        m_rng->SetAttribute("Min", DoubleValue(0.0));
        m_rng->SetAttribute("Max", DoubleValue(static_cast<double>(m_addrs.size() - 1)));
        m_rng->SetStream(static_cast<int64_t>(m_myIdx) + 2000);

        // RNG jitter khoi dong [0, interval) de cac node khong gui dong thoi
        Ptr<UniformRandomVariable> jitterRng = CreateObject<UniformRandomVariable>();
        jitterRng->SetAttribute("Min", DoubleValue(0.0));
        jitterRng->SetAttribute("Max", DoubleValue(m_interval));
        jitterRng->SetStream(static_cast<int64_t>(m_myIdx) + 4000);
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
        m_socket->Send(Create<Packet>(m_pktSize));

        m_sendEvent = Simulator::Schedule(Seconds(m_interval),
                                          &RandomDstSender::SendPacket, this);
    }

    Ptr<Socket>              m_socket;
    std::vector<Ipv4Address> m_addrs;
    uint32_t                 m_myIdx{0};
    uint16_t                 m_port{9};
    uint32_t                 m_pktSize;
    double                   m_interval;
    EventId                  m_sendEvent;
    Ptr<UniformRandomVariable> m_rng;
};

NS_OBJECT_ENSURE_REGISTERED(RandomDstSender);

// ---------------------------------------------------------------------------
// AodvExample
// ---------------------------------------------------------------------------
class AodvExample
{
  public:
    AodvExample();
    bool Configure(int argc, char** argv);
    void Run();
    void Report(std::ostream& os);

  private:
    uint32_t m_size{10};          ///< So node
    double   m_totalTime{300.0};  ///< Thoi gian mo phong (s)
    double   m_speed{0.5};        ///< Toc do di chuyen co dinh (m/s)
    double   m_radioRange{4.0};   ///< Ban kinh phu song (m)
    double   m_areaX{20.0};       ///< Chieu ngang khu vuc (m)
    double   m_areaY{20.0};       ///< Chieu doc khu vuc (m)
    double   m_interval{1.0};     ///< 1 goi moi giay
    uint32_t m_pktSize{64};       ///< Kich thuoc goi (bytes)
    bool     m_pcap{false};
    bool     m_printRoutes{false};

    NodeContainer          m_nodes;
    NetDeviceContainer     m_devices;
    Ipv4InterfaceContainer m_interfaces;

    void CreateNodes();
    void CreateDevices();
    void InstallInternetStack();
    void InstallApplications();
    void SchedulePositionLog(double intervalS);
};

AodvExample::AodvExample()
{
}

bool
AodvExample::Configure(int argc, char** argv)
{
    SeedManager::SetSeed(12345);
    CommandLine cmd(__FILE__);
    cmd.AddValue("size",    "So node",                          m_size);
    cmd.AddValue("time",    "Thoi gian mo phong (s)",           m_totalTime);
    cmd.AddValue("speed",   "Toc do di chuyen co dinh (m/s)",   m_speed);
    cmd.AddValue("radio",   "Ban kinh phu song (m)",            m_radioRange);
    cmd.AddValue("areaX",   "Chieu ngang khu vuc (m)",          m_areaX);
    cmd.AddValue("areaY",   "Chieu doc khu vuc (m)",            m_areaY);
    cmd.AddValue("interval","Khoang thoi gian gui goi (s)",     m_interval);
    cmd.AddValue("pktSize", "Kich thuoc goi (bytes)",           m_pktSize);
    cmd.AddValue("pcap",    "Bat ghi PCAP",                     m_pcap);
    cmd.AddValue("printRoutes", "In routing table",             m_printRoutes);
    cmd.Parse(argc, argv);

    if (m_size < 2)
    { std::cerr << "Error: size >= 2\n"; return false; }
    if (m_totalTime <= 0.0)
    { std::cerr << "Error: time > 0\n"; return false; }
    if (m_speed <= 0.0)
    { std::cerr << "Error: speed > 0\n"; return false; }
    if (m_radioRange <= 0.0)
    { std::cerr << "Error: radio > 0\n"; return false; }
    if (m_areaX <= 0.0 || m_areaY <= 0.0)
    { std::cerr << "Error: areaX, areaY > 0\n"; return false; }

    NS_LOG_UNCOND("Config [MOBILITY]: n=" << m_size
                  << " speed=" << m_speed << "m/s (fixed)"
                  << " r=" << m_radioRange << "m"
                  << " area=" << m_areaX << "x" << m_areaY << "m"
                  << " interval=" << m_interval << "s"
                  << " time=" << m_totalTime << "s");
    NS_LOG_UNCOND("  Traffic: ALL nodes -> random dst, 1 pkt every "
                  << m_interval << "s");
    NS_LOG_UNCOND("  Mobility: RandomWaypoint, waypoint/direction fully random"
                  << " (independent of routing layer)");
    return true;
}

void
AodvExample::CreateNodes()
{
    m_nodes.Create(m_size);
    for (uint32_t i = 0; i < m_size; ++i)
        Names::Add("node-" + std::to_string(i), m_nodes.Get(i));

    // PositionAllocator: vi tri ban dau random trong vung
    std::string xRange = "ns3::UniformRandomVariable[Min=0.0|Max="
                         + std::to_string(m_areaX) + "]";
    std::string yRange = "ns3::UniformRandomVariable[Min=0.0|Max="
                         + std::to_string(m_areaY) + "]";

    Ptr<RandomRectanglePositionAllocator> posAlloc =
        CreateObject<RandomRectanglePositionAllocator>();
    posAlloc->SetAttribute("X", StringValue(xRange));
    posAlloc->SetAttribute("Y", StringValue(yRange));

    // Toc do co dinh = m_speed, nhung HUONG va WAYPOINT hoan toan random
    // (UniformRandomVariable cho PositionAllocator cua waypoint tiep theo).
    // Pause = 0 de di chuyen lien tuc.
    // RandomWaypointMobilityModel chon waypoint ke tiep doc lap voi routing.
    std::string speedStr = "ns3::ConstantRandomVariable[Constant="
                           + std::to_string(m_speed) + "]";

    MobilityHelper mobility;
    mobility.SetPositionAllocator(posAlloc);
    mobility.SetMobilityModel(
        "ns3::RandomWaypointMobilityModel",
        "Speed",             StringValue(speedStr),
        "Pause",             StringValue("ns3::ConstantRandomVariable[Constant=0.0]"),
        "PositionAllocator", PointerValue(posAlloc));
    mobility.Install(m_nodes);
}

void
AodvExample::CreateDevices()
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
        phy.EnablePcapAll("dpcr");
}

void
AodvExample::InstallInternetStack()
{
    AodvHelper aodvHelper;

    InternetStackHelper internet;
    internet.SetRoutingHelper(aodvHelper);
    internet.Install(m_nodes);

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.0.0.0", "255.0.0.0");
    m_interfaces = ipv4.Assign(m_devices);

    if (m_printRoutes)
    {
        Ptr<OutputStreamWrapper> routingStream = Create<OutputStreamWrapper>("aodv.routes", std::ios::out);
        aodvHelper.PrintRoutingTableAllAt(Seconds(0.2), routingStream);
        for (double t = 4.2; t < m_totalTime; t += 4.0)
            aodvHelper.PrintRoutingTableAllAt(Seconds(t), routingStream);
    }
}

void
AodvExample::InstallApplications()
{
    const uint16_t port      = 9;
    const double   startTime = 0.5;                  // sau T_setup ~170ms
    const double   stopTime  = m_totalTime - 10.0;   // cho goi cuoi kip deliver

    uint32_t n = m_nodes.GetN();

    // Thu thap dia chi tat ca node
    std::vector<Ipv4Address> allAddrs;
    allAddrs.reserve(n);
    for (uint32_t i = 0; i < n; ++i)
        allAddrs.push_back(m_interfaces.GetAddress(i));

    PacketSinkHelper sink("ns3::UdpSocketFactory",
                          InetSocketAddress(Ipv4Address::GetAny(), port));

    for (uint32_t i = 0; i < n; ++i)
    {
        // --- Sink: nhan goi tu bat ky ai ---
        ApplicationContainer sinkApp = sink.Install(m_nodes.Get(i));
        sinkApp.Start(Seconds(0.0));
        sinkApp.Stop(Seconds(m_totalTime));

        // --- Sender: gui 1 goi/giay den dst random ---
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
AodvExample::SchedulePositionLog(double intervalS)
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
                            &AodvExample::SchedulePositionLog, this, intervalS);
}

uint32_t g_aodvControlBytes = 0;
uint32_t g_aodvRreqCount = 0;

void AodvTxTrace(std::string context, Ptr<const Packet> packet, Ptr<Ipv4> ipv4, uint32_t interface)
{
    Ipv4Header ipHdr;
    if (packet->PeekHeader(ipHdr))
    {
        if (ipHdr.GetProtocol() == 17) // UDP
        {
            Ptr<Packet> p = packet->Copy();
            p->RemoveHeader(ipHdr);
            UdpHeader udpHdr;
            if (p->PeekHeader(udpHdr))
            {
                if (udpHdr.GetDestinationPort() == 654 || udpHdr.GetSourcePort() == 654)
                {
                    p->RemoveHeader(udpHdr);
                    g_aodvControlBytes += packet->GetSize(); // Include IP + UDP headers to match DPCR
                    
                    ns3::aodv::TypeHeader aodvType;
                    if (p->PeekHeader(aodvType)) {
                        if (aodvType.Get() == ns3::aodv::AODVTYPE_RREQ) {
                            g_aodvRreqCount++;
                        }
                    }
                }
            }
        }
    }
}

void
AodvExample::Run()
{
    CreateNodes();
    CreateDevices();
    InstallInternetStack();
    InstallApplications();
    SchedulePositionLog(1.0);   // log vi tri moi 1s de theo doi mobility
    Config::Connect("/NodeList/*/$ns3::Ipv4L3Protocol/Tx", MakeCallback(&AodvTxTrace));

    FlowMonitorHelper flowmon;
    Ptr<FlowMonitor> monitor = flowmon.InstallAll();

    Simulator::Stop(Seconds(m_totalTime));
    Simulator::Run();

    monitor->CheckForLostPackets();
    std::map<FlowId, FlowMonitor::FlowStats> stats = monitor->GetFlowStats();
    Ptr<Ipv4FlowClassifier> classifier = DynamicCast<Ipv4FlowClassifier>(flowmon.GetClassifier());
    uint64_t txPackets = 0;
    uint64_t rxPackets = 0;
    double totalDelayMs = 0.0;
    for (auto const& stat : stats) {
        Ipv4FlowClassifier::FiveTuple t = classifier->FindFlow(stat.first);
        if (t.destinationPort == 9) {
            txPackets += stat.second.txPackets;
            rxPackets += stat.second.rxPackets;
            totalDelayMs += stat.second.delaySum.GetMilliSeconds();
        }
    }
    double pdr = (txPackets > 0) ? ((double)rxPackets / txPackets * 100.0) : 0.0;
    double avgDelay = (rxPackets > 0) ? (totalDelayMs / rxPackets) : 0.0;

    std::cout << "\n=== FlowMonitor Data Metrics ===\n";
    std::cout << "  Data Packets Sent:       " << txPackets << "\n";
    std::cout << "  Data Packets Received:   " << rxPackets << "\n";
    std::cout << "  Data PDR (%):            " << std::fixed << std::setprecision(2) << pdr << "\n";
    std::cout << "  Avg E2E Delay (ms):      " << std::fixed << std::setprecision(3) << avgDelay << "\n\n";

    monitor->SerializeToXmlFile("aodv-mobility-flowmon.xml", true, true);

    std::cout << "=== AODV Metrics Summary ===\n";
    std::cout << "  RREQ Count:              " << g_aodvRreqCount << "\n";
    std::cout << "  Control Bytes:           " << g_aodvControlBytes << "\n";

    Simulator::Destroy();
}

void
AodvExample::Report(std::ostream& os)
{

}

int
main(int argc, char* argv[])
{
    AodvExample example;
    if (!example.Configure(argc, argv))
        return 1;
    example.Run();
    example.Report(std::cout);
    return 0;
}
