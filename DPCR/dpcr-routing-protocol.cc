#include "dpcr-routing-protocol.h"

#include <ns3/double.h>
#include <ns3/inet-socket-address.h>
#include <ns3/ipv4-l3-protocol.h>
#include <ns3/udp-header.h>
#include <ns3/ipv4-route.h>
#include <ns3/log.h>
#include <ns3/names.h>
#include <ns3/random-variable-stream.h>
#include <ns3/simulator.h>
#include <ns3/socket-factory.h>
#include <ns3/uinteger.h>
#include <ns3/udp-socket-factory.h>
#include <ns3/ipv4-interface.h>
#include <ns3/wifi-mac-header.h>
#include <sstream>

NS_LOG_COMPONENT_DEFINE("DpcrProtocol");

namespace ns3
{
namespace dpcr
{

// Hop-count ceiling cho RREQ và RREP forwarding.
// uint8_t max = 255; giới hạn thực tế ở 32 để ngăn wrap-around và
// phát hiện sớm routing loop trước khi IP TTL can thiệp.
// Giá trị 32 đủ cho mạng MANET 100 node với diameter thực tế < 20 hop.
static constexpr uint8_t DPCR_MAX_HOP_COUNT = 32;

// ─── RreqCache ───────────────────────────────────────────────────────────────

RreqCache::RreqCache(size_t maxSize)
    : m_maxSize(maxSize)
{
}

bool
RreqCache::IsNew(const RreqCacheKey& key) const
{
    return m_cache.find(key) == m_cache.end();
}

bool
RreqCache::UpdateEntry(const RreqCacheKey& key, uint8_t hopCount, Ipv4Address prevHop)
{
    auto it = m_cache.find(key);
    if (it == m_cache.end())
    {
        // Thêm mới
        if (m_cache.size() >= m_maxSize)
        {
            EvictLru();
        }
        RreqCacheEntry entry;
        entry.hopCount  = hopCount;
        entry.prevHop   = prevHop;
        entry.timestamp = Simulator::Now();
        m_cache.emplace(key, entry);
        m_lruList.push_back(key);
        m_lruIndex.emplace(key, std::prev(m_lruList.end()));
        return true; // lần đầu → forward
    }
    // Cập nhật nếu hopCount tốt hơn — nhưng KHÔNG forward lại
    // vì node nay da forward RREQ nay truoc do roi,
    // downstream da nhan duoc, chi can cap nhat reverse route la du.
    if (hopCount < it->second.hopCount)
    {
        it->second.hopCount  = hopCount;
        it->second.prevHop   = prevHop;
        it->second.timestamp = Simulator::Now();
        TouchKey(key);
        return false; // shorter path found — cap nhat cache nhung KHONG forward lai
    }
    TouchKey(key);
    return false; // khong cai thien → drop
}

bool
RreqCache::Lookup(const RreqCacheKey& key, RreqCacheEntry& out) const
{
    auto it = m_cache.find(key);
    if (it == m_cache.end())
    {
        return false;
    }
    out = it->second;
    return true;
}

void
RreqCache::Clear()
{
    m_cache.clear();
    m_lruList.clear();
    m_lruIndex.clear();
}

void
RreqCache::EvictLru()
{
    if (m_lruList.empty())
        return;
    const RreqCacheKey& oldest = m_lruList.front();
    m_cache.erase(oldest);
    m_lruIndex.erase(oldest);
    m_lruList.pop_front();
}

void
RreqCache::TouchKey(const RreqCacheKey& key)
{
    auto it = m_lruIndex.find(key);
    if (it == m_lruIndex.end())
        return;
    m_lruList.erase(it->second);
    m_lruList.push_back(key);
    it->second = std::prev(m_lruList.end());
}

// ─── DpcrProtocol ────────────────────────────────────────────────────────────

const uint32_t DpcrProtocol::DPCR_PORT = 655;

NS_OBJECT_ENSURE_REGISTERED(DpcrProtocol);

TypeId
DpcrProtocol::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::dpcr::DpcrProtocol")
            .SetParent<Ipv4RoutingProtocol>()
            .SetGroupName("Dpcr")
            .AddConstructor<DpcrProtocol>()
            .AddAttribute("P_GO",
                          "Xác suất một node tự chọn vai trò Group Owner",
                          DoubleValue(0.3),
                          MakeDoubleAccessor(&DpcrProtocol::m_pGO),
                          MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("T_Cycle",
                          "Chu kỳ Hard Flush",
                          TimeValue(Seconds(30.0)),
                          MakeTimeAccessor(&DpcrProtocol::m_tCycle),
                          MakeTimeChecker())
            .AddAttribute("K_Max",
                          "Ngưỡng MAC retry tối đa",
                          UintegerValue(3),
                          MakeUintegerAccessor(&DpcrProtocol::m_kMax),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("RreqCacheSize",
                          "Kích thước LRU cache cho RREQ",
                          UintegerValue(64),
                          MakeUintegerAccessor(&DpcrProtocol::m_rreqCacheSize),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("MicroTimeout",
                          "Thời gian chờ Local Repair",
                          TimeValue(MilliSeconds(5)),
                          MakeTimeAccessor(&DpcrProtocol::m_microTimeout),
                          MakeTimeChecker())
            .AddAttribute("CwMin",
                          "Contention window minimum for Orphan backoff (seconds)",
                          DoubleValue(0.010),
                          MakeDoubleAccessor(&DpcrProtocol::m_cwMin),
                          MakeDoubleChecker<double>(0.0))
            .AddAttribute("Alpha",
                          "Backoff increment per neighbor (seconds)",
                          DoubleValue(0.005),
                          MakeDoubleAccessor(&DpcrProtocol::m_alpha),
                          MakeDoubleChecker<double>(0.0));
    return tid;
}

DpcrProtocol::DpcrProtocol()
    : m_rreqCache(64),
      m_hardFlushTimer(Timer::CANCEL_ON_DESTROY)
{
}

DpcrProtocol::~DpcrProtocol()
{
}

void
DpcrProtocol::DoDispose()
{
    if (m_socket)
    {
        m_socket->Close();
        m_socket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket>>());
        m_socket = nullptr;
    }
    m_ipv4    = nullptr;
    m_metrics = nullptr;
    m_rng     = nullptr;
    m_hardFlushTimer.Cancel();
    Simulator::Cancel(m_orphanBackoffEvent);
    Ipv4RoutingProtocol::DoDispose();
}

void
DpcrProtocol::DoInitialize()
{
    // Initialize RNG
    m_rng = CreateObject<UniformRandomVariable>();

    // Re-size RREQ cache now that attributes have been applied
    m_rreqCache = RreqCache(m_rreqCacheSize);

    Ipv4RoutingProtocol::DoInitialize();

    // Kick off the first cluster setup cycle
    StartClusterSetup();

    // Schedule the first Hard Flush at t = T_cycle (Req 5.1)
    ScheduleHardFlush();
}

// ─── Ipv4RoutingProtocol interface ───────────────────────────────────────────

Ptr<Ipv4Route>
DpcrProtocol::RouteOutput(Ptr<Packet>          p,
                           const Ipv4Header&    header,
                           Ptr<NetDevice>       /*oif*/,
                           Socket::SocketErrno& sockerr)
{
    NS_LOG_FUNCTION(this << header.GetDestination());

    Ipv4Address dst   = header.GetDestination();
    Ipv4Address local = GetLocalAddress();

    // Broadcast / local delivery — pass through immediately
    if (dst.IsBroadcast() || dst == local)
    {
        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetDestination(dst);
        route->SetGateway(dst);
        route->SetSource(local);
        if (m_ipv4 && m_ipv4->GetNInterfaces() > 1)
            route->SetOutputDevice(m_ipv4->GetNetDevice(1));
        sockerr = Socket::ERROR_NOTERROR;
        return route;
    }

    // Look up routing table
    RoutingTableEntry entry;
    if (m_routingTable.LookupRoute(dst, entry))
    {
        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetDestination(dst);
        route->SetGateway(entry.nextHopId);
        route->SetSource(local);
        // Use the first non-loopback interface as output device
        if (m_ipv4)
        {
            for (uint32_t i = 1; i < m_ipv4->GetNInterfaces(); ++i)
            {
                route->SetOutputDevice(m_ipv4->GetNetDevice(i));
                break;
            }
        }
        sockerr = Socket::ERROR_NOTERROR;
        NS_LOG_INFO("RouteOutput: route found to " << dst << " via " << entry.nextHopId);
        return route;
    }

    // No route — enqueue packet and trigger RREQ
    NS_LOG_INFO("RouteOutput: no route to " << dst << ", enqueuing and sending RREQ");
    if (p)
    {
        uint32_t prevCycleRetryCount = 0;
        if (m_pendingQueue.Contains(dst))
        {
            PendingQueueEntry evicted;
            if (m_pendingQueue.Dequeue(dst, evicted))
            {
                prevCycleRetryCount = evicted.cycleRetryCount; // kế thừa bộ đếm
                if (evicted.payload)
                {
                    if (evicted.payload->GetUid() != p->GetUid())
                    {
                        NS_LOG_DEBUG("RouteOutput: replacing pending packet for " << dst
                                     << " with uid=" << p->GetUid()
                                     << " cycleRetry=" << prevCycleRetryCount);
                    }
                }
            }
        }

        PendingQueueEntry pqe(dst, p->Copy(), header, Ipv4RoutingProtocol::UnicastForwardCallback(), Simulator::Now());
        pqe.cycleRetryCount = prevCycleRetryCount; // kế thừa từ gói bị overwrite
        m_pendingQueue.Enqueue(pqe);
    }
    // Suppress duplicate RREQs for the same destination while one is in-flight
    if (m_pendingRreq.count(dst) == 0)
    {
        m_pendingRreq.insert(dst);
        SendRreq(dst);
    }
    else
    {
        NS_LOG_DEBUG("RouteOutput: RREQ already in-flight for " << dst << ", suppressing duplicate");
    }

    sockerr = Socket::ERROR_NOROUTETOHOST;
    return nullptr;
}

bool
DpcrProtocol::RouteInput(Ptr<const Packet>              p,
                          const Ipv4Header&               header,
                          Ptr<const NetDevice>            idev,
                          const UnicastForwardCallback&   ucb,
                          const MulticastForwardCallback& /*mcb*/,
                          const LocalDeliverCallback&     lcb,
                          const ErrorCallback&            /*ecb*/)
{
    NS_LOG_FUNCTION(this << header.GetDestination());

    Ipv4Address dst   = header.GetDestination();
    Ipv4Address local = GetLocalAddress();

    // Local delivery (for us or broadcast)
    if (dst == local || dst.IsBroadcast())
    {
        if (!lcb.IsNull())
        {
            lcb(p, header, idev->GetIfIndex());
            return true;
        }
        return false;
    }

    // Forwarding: look up routing table
    RoutingTableEntry entry;
    if (m_routingTable.LookupRoute(dst, entry))
    {
        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetDestination(dst);
        route->SetGateway(entry.nextHopId);
        route->SetSource(local);
        if (m_ipv4)
        {
            for (uint32_t i = 1; i < m_ipv4->GetNInterfaces(); ++i)
            {
                route->SetOutputDevice(m_ipv4->GetNetDevice(i));
                break;
            }
        }
        // Lưu prevHop = immediate upstream node (node ngay trước vừa forward gói này đến đây).
        {
            bool foundPrevHop = false;

            auto macIt = m_lastMacSender.find(GetPointer(idev));
            if (macIt != m_lastMacSender.end())
            {
                auto ipIt = m_macToIpMap.find(macIt->second);
                if (ipIt != m_macToIpMap.end())
                {
                    m_prevHopMap[dst] = ipIt->second;
                    foundPrevHop = true;
                    NS_LOG_DEBUG("RouteInput: prevHop for dst=" << dst
                                 << " = " << ipIt->second
                                 << " (via PromiscRx Addr2 " << macIt->second << ")");
                }
            }

            if (!foundPrevHop)
            {
                // Fallback: MAC→IP chưa resolve (ARP chưa xong).
                Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
                if (l3)
                {
                    uint32_t ifIdx = idev->GetIfIndex();
                    if (ifIdx < m_ipv4->GetNInterfaces())
                    {
                        Ptr<Ipv4Interface> iface = l3->GetInterface(ifIdx);
                        Ptr<ArpCache> arpCache = iface ? iface->GetArpCache() : nullptr;
                        if (arpCache)
                        {
                            RoutingTableEntry revEntry;
                            if (m_routingTable.LookupRoute(header.GetSource(), revEntry))
                            {
                                ArpCache::Entry* arpEntry = arpCache->Lookup(revEntry.nextHopId);
                                if (arpEntry && arpEntry->IsAlive())
                                {
                                    m_prevHopMap[dst] = revEntry.nextHopId;
                                    foundPrevHop = true;
                                    NS_LOG_DEBUG("RouteInput: prevHop for dst=" << dst
                                                 << " = " << revEntry.nextHopId
                                                 << " (via reverse route fallback)");
                                }
                            }
                        }
                    }
                }
            }

            if (!foundPrevHop)
            {
                // Last-resort fallback: chỉ đúng với 1-hop path.
                m_prevHopMap[dst] = header.GetSource();
                NS_LOG_DEBUG("RouteInput: prevHop for dst=" << dst
                             << " last-resort fallback = " << header.GetSource());
            }
        }
        ucb(route, p, header);
        return true;
    }

    // No route — enqueue and trigger route discovery
    NS_LOG_INFO("RouteInput: no route to " << dst << ", enqueuing and sending RREQ");
    Ptr<Packet> copy = p->Copy();
    PendingQueueEntry pqe(dst, copy, header, ucb, Simulator::Now());
    m_pendingQueue.Enqueue(pqe);
    if (m_pendingRreq.count(dst) == 0)
    {
        m_pendingRreq.insert(dst);
        SendRreq(dst);
    }
    return true; // Handled — will deliver when route is found
}

void
DpcrProtocol::NotifyInterfaceUp(uint32_t interface)
{
    NS_LOG_FUNCTION(this << interface);

    if (m_socket)
        return; // Socket already created

    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    if (!l3)
        return;

    // Create a UDP socket for all DPCR control traffic
    TypeId tid = TypeId::LookupByName("ns3::UdpSocketFactory");
    m_socket = Socket::CreateSocket(GetObject<Node>(), tid);

    InetSocketAddress local = InetSocketAddress(Ipv4Address::GetAny(), DPCR_PORT);
    if (m_socket->Bind(local) < 0)
    {
        NS_LOG_ERROR("DpcrProtocol: failed to bind socket on port " << DPCR_PORT);
        m_socket = nullptr;
        return;
    }
    m_socket->SetAllowBroadcast(true);
    m_socket->SetRecvCallback(MakeCallback(&DpcrProtocol::RecvPacket, this));

    // Hook into WifiMac for TX failure detection (Task 12.1)
    Ptr<NetDevice> dev = m_ipv4->GetNetDevice(interface);
    if (dev)
    {
        RegisterMacCallback(dev);
    }

    if (m_ipv4->GetNAddresses(interface) > 0)
    {
        Ipv4Address addr = m_ipv4->GetAddress(interface, 0).GetLocal();
        NS_LOG_INFO("DpcrProtocol: interface " << interface << " up, addr=" << addr);
    }
}

void
DpcrProtocol::NotifyInterfaceDown(uint32_t interface)
{
    NS_LOG_FUNCTION(this << interface);
    if (m_ipv4->GetNAddresses(interface) > 0)
    {
        Ipv4Address addr = m_ipv4->GetAddress(interface, 0).GetLocal();
        m_routingTable.DeleteEntriesVia(addr);
    }
}

void
DpcrProtocol::NotifyAddAddress(uint32_t iface, Ipv4InterfaceAddress address)
{
    NS_LOG_FUNCTION(this << iface << address);
}

void
DpcrProtocol::NotifyRemoveAddress(uint32_t iface, Ipv4InterfaceAddress address)
{
    NS_LOG_FUNCTION(this << iface << address);
    m_routingTable.DeleteEntriesVia(address.GetLocal());
}

void
DpcrProtocol::SetIpv4(Ptr<Ipv4> ipv4)
{
    NS_ASSERT(m_ipv4 == nullptr);
    m_ipv4 = ipv4;
}

void
DpcrProtocol::PrintRoutingTable(Ptr<OutputStreamWrapper> stream, Time::Unit /*unit*/) const
{
    m_routingTable.Print(stream);
}

// ─── Cluster Setup ───────────────────────────────────────────────────────────

// 9.1
void
DpcrProtocol::StartClusterSetup()
{
    m_orphanHandled = false;

    // Sample RNG to decide initial role — ghi vào shadow
    double r = m_rng->GetValue(0.0, 1.0);
    if (r <= m_pGO)
    {
        m_shadowState.role = NodeRole::GO;
        // GOs broadcast their role immediately
        Simulator::ScheduleNow(&DpcrProtocol::SendSetupGo, this);
    }
    else
    {
        m_shadowState.role = NodeRole::GM;
    }

    // Schedule 2-phase cluster setup:
    //   T_phase1 = 50ms : EndPhase1 — ket thuc pha 1, kiem tra orphan
    //   T_phase1+T_phase2 = 170ms : ComputeNM — swap shadow→main + Hard Flush RT
    Simulator::Schedule(m_tPhase1,             &DpcrProtocol::EndPhase1, this);
    Simulator::Schedule(m_tPhase1 + m_tPhase2, &DpcrProtocol::ComputeNM, this);

    NS_LOG_INFO("StartClusterSetup: node=" << GetLocalAddress()
                << " shadowRole=" << (m_shadowState.role == NodeRole::GO ? "GO" : "GM"));
}

// 9.2
void
DpcrProtocol::SendSetupGo()
{
    DpcrHeader hdr(MessageType::SETUP_GO, GetNodeId(), 0);
    Ptr<Packet> p = Create<Packet>();
    p->AddHeader(hdr);
    SendPacket(p, Ipv4Address("255.255.255.255"), true);
    NS_LOG_INFO("SendSetupGo from " << GetLocalAddress());
}

// 9.3
void
DpcrProtocol::RecvSetupGo(Ptr<Packet> /*p*/, Ipv4Address sender)
{
    // Ghi sender vào shadow buffer — sẽ swap vào main khi T_setup kết thúc
    m_shadowState.goList.insert(sender);
    m_shadowState.neighbors.insert(sender);

    // Neu dang la ORPHAN va nhan duoc SETUP_GO → huy backoff, quay lai GM
    if (m_shadowState.role == NodeRole::ORPHAN)
    {
        Simulator::Cancel(m_orphanBackoffEvent);
        m_shadowState.role = NodeRole::GM;
        NS_LOG_INFO("RecvSetupGo: ORPHAN -> GM (backoff cancelled), GO=" << sender);
    }

    uint8_t goCount = static_cast<uint8_t>(
        std::min(m_shadowState.goList.size(), static_cast<size_t>(255)));
    std::vector<uint8_t> buf;
    buf.push_back(goCount);
    uint8_t cnt = 0;
    for (const Ipv4Address& go : m_shadowState.goList)
    {
        if (cnt >= goCount) break;
        uint32_t raw = go.Get();
        buf.push_back((raw >> 24) & 0xFF);
        buf.push_back((raw >> 16) & 0xFF);
        buf.push_back((raw >>  8) & 0xFF);
        buf.push_back( raw        & 0xFF);
        ++cnt;
    }
    Ptr<Packet> bcast = Create<Packet>(buf.data(), buf.size());
    DpcrHeader  reply(MessageType::SETUP_GM, GetNodeId(), 0);
    bcast->AddHeader(reply);

    SendPacket(bcast, Ipv4Address("255.255.255.255"), true);

    NS_LOG_INFO("RecvSetupGo: broadcast SETUP_GM from " << GetLocalAddress()
                << " goListSize=" << m_shadowState.goList.size());
    NS_LOG_INFO("BCAST_RECV SETUP_GO from=" << sender << " recver=" << GetLocalAddress());
}

void
DpcrProtocol::RecvSetupGm(Ptr<Packet> p, Ipv4Address sender)
{
    Ptr<Packet> pkt = p->Copy();
    DpcrHeader  hdr;
    pkt->RemoveHeader(hdr);   // bỏ DpcrHeader (đã parse bởi RecvPacket)

    std::set<Ipv4Address> senderGoList;
    if (pkt->GetSize() >= 1)
    {
        uint8_t  buf[1 + 255 * 4];
        uint32_t len = std::min(pkt->GetSize(), static_cast<uint32_t>(sizeof(buf)));
        pkt->CopyData(buf, len);
        uint8_t  count  = buf[0];
        uint32_t needed = 1 + count * 4u;
        if (len >= needed)
        {
            for (uint8_t i = 0; i < count; ++i)
            {
                uint32_t raw =
                    (static_cast<uint32_t>(buf[1 + i*4    ]) << 24) |
                    (static_cast<uint32_t>(buf[1 + i*4 + 1]) << 16) |
                    (static_cast<uint32_t>(buf[1 + i*4 + 2]) <<  8) |
                     static_cast<uint32_t>(buf[1 + i*4 + 3]);
                senderGoList.insert(Ipv4Address(raw));
            }
        }
    }

    // Ghi sender vào neighbors (shadow)
    m_shadowState.neighbors.insert(sender);

    // Luu GO_List(sender) vao neighborGoList shadow — dung trong ComputeNM va HandleOrphan
    m_shadowState.neighborGoList[sender] = senderGoList;

    // === Xu ly theo vai tro shadow cua minh ===

    if (m_shadowState.role == NodeRole::GO)
    {
        // GO nhan SETUP_GM → ghi sender vao gmMembers (NO list) trong shadow
        m_shadowState.gmMembers.insert(sender);
        NS_LOG_INFO("RecvSetupGm (GO): added " << sender
                    << " to shadow.gmMembers, goListSize=" << senderGoList.size());
        NS_LOG_INFO("BCAST_RECV SETUP_GM from=" << sender << " recver=" << GetLocalAddress());
        return;
    }

    if (m_shadowState.role == NodeRole::ORPHAN)
    {
        if (!senderGoList.empty())
        {
            Simulator::Cancel(m_orphanBackoffEvent);
            m_shadowState.role = NodeRole::GM;
            NS_LOG_INFO("RecvSetupGm: ORPHAN -> GM via NM sender=" << sender);
        }
    }

    // NM check: sender la GM lang gieng co GO ma minh chua biet
    bool isNM = false;
    if (!senderGoList.empty())
    {
        for (const Ipv4Address& go : senderGoList)
        {
            if (m_shadowState.goList.count(go) == 0)
            {
                isNM = true;
                break;
            }
        }
    }

    if (isNM)
    {
        m_shadowState.nmSet.insert(sender);
        NS_LOG_INFO("RecvSetupGm (GM): added " << sender
                    << " to shadow.nmSet, nmSet.size="
                    << m_shadowState.nmSet.size());
    }
    else
    {
        NS_LOG_INFO("RecvSetupGm (GM): sender=" << sender
                    << " goListSize=" << senderGoList.size()
                    << " — not added to nmSet");
    }
    NS_LOG_INFO("BCAST_RECV SETUP_GM from=" << sender << " recver=" << GetLocalAddress());
}

void
DpcrProtocol::EndPhase1()
{
    NS_LOG_INFO("EndPhase1: node=" << GetLocalAddress()
                << " shadowRole=" << static_cast<int>(m_shadowState.role)
                << " goList.size=" << m_shadowState.goList.size()
                << " nmSet.size="  << m_shadowState.nmSet.size()
                << " gmMembers.size=" << m_shadowState.gmMembers.size());

    // Kiem tra orphan tren shadow va khoi dong backoff neu can.
    HandleOrphan();
}

// 9.4
void
DpcrProtocol::ComputeNM()
{
    // === Swap shadow → main ===
    m_clusterState = m_shadowState;

    NS_LOG_INFO("ComputeNM: swapped shadow→main"
                << " role=" << static_cast<int>(m_clusterState.role)
                << " goList.size=" << m_clusterState.goList.size()
                << " nmSet.size="  << m_clusterState.nmSet.size()
                << " gmMembers.size=" << m_clusterState.gmMembers.size());

    {
        std::ostringstream goListStr, gmStr, nmStr;
        bool first = true;
        for (const auto& a : m_clusterState.goList)
        { goListStr << (first ? "" : ",") << a; first = false; }
        first = true;
        for (const auto& a : m_clusterState.gmMembers)
        { gmStr << (first ? "" : ",") << a; first = false; }
        first = true;
        for (const auto& a : m_clusterState.nmSet)
        { nmStr << (first ? "" : ",") << a; first = false; }
        NS_LOG_INFO("TOPO node=" << GetLocalAddress()
                    << " role=" << static_cast<int>(m_clusterState.role)
                    << " goList=" << goListStr.str()
                    << " gmMembers=" << gmStr.str()
                    << " nmSet=" << nmStr.str());
    }

    // === Hard Flush RT ===
    if (m_hardFlushCycle >= 2)
    {
        size_t flushed = m_routingTable.Flush();
        NS_LOG_INFO("ComputeNM: Hard Flush executed, flushed=" << flushed << " RT entries");
    }
    else
    {
        NS_LOG_INFO("ComputeNM: cycle 1 — skipping Hard Flush (initial setup)");
    }

    {
        auto pendingDsts = m_pendingQueue.GetPendingDestinations();
        for (const auto& dst : pendingDsts)
        {
            if (m_pendingRreq.count(dst) == 0)
            {
                NS_LOG_INFO("ComputeNM: re-triggering RREQ for queued dst=" << dst);
                m_pendingRreq.insert(dst);
                SendRreq(dst);
            }
        }
    }
}

// 9.5
void
DpcrProtocol::HandleOrphan()
{
    // Guard: only once per cycle
    if (m_orphanHandled)
        return;

    // Chi GM moi co the la orphan — kiem tra tren shadow
    if (m_shadowState.role != NodeRole::GM)
        return;

    if (!m_shadowState.goList.empty())
        return;

    bool anyNeighborKnowsGo = false;
    for (const auto& kv : m_shadowState.neighborGoList)
    {
        if (!kv.second.empty())
        {
            anyNeighborKnowsGo = true;
            break;
        }
    }

    if (anyNeighborKnowsGo)
        return;

    // Orphan thuc su: ca vung nay khong co ket noi voi backbone GO nao
    m_orphanHandled      = true;
    m_shadowState.role   = NodeRole::ORPHAN;

    // Backoff = U(0, CW_min + α × |N(v)|)
    double maxBackoff = m_cwMin + m_alpha *
                        static_cast<double>(m_shadowState.neighbors.size());
    double delay = m_rng->GetValue(0.0, maxBackoff);

    Simulator::Cancel(m_orphanBackoffEvent);
    m_orphanBackoffEvent = Simulator::Schedule(
        Seconds(delay), &DpcrProtocol::OrphanBackoffExpired, this);

    NS_LOG_INFO("HandleOrphan: true orphan — no GO reachable in neighborhood"
                << " backoff=" << delay << "s");
}

void
DpcrProtocol::OrphanBackoffExpired()
{
    // Orphan thắng backoff → tự thăng lên GO trong shadow
    m_shadowState.role = NodeRole::GO;
    SendSetupGo();
    NS_LOG_INFO("OrphanBackoffExpired: promoted to GO (shadow)");
}

// ─── Route Discovery stubs ───────────────────────────────────────────────────

// ─── Task 10.1 — SendRreq ────────────────────────────────────────────────────

void
DpcrProtocol::SendRreq(Ipv4Address dst)
{
    // 1. Increment sequence number
    ++m_rreqIdSeq;

    // 2. Build packet: DpcrHeader (outermost) wraps RreqExtHeader
    uint16_t targetId = static_cast<uint16_t>(dst.Get() & 0xFFFF);

    RreqExtHeader ext;
    ext.rreqId   = m_rreqIdSeq;
    ext.hopCount = 0;

    DpcrHeader hdr(MessageType::RREQ, GetNodeId(), targetId);

    Ptr<Packet> p = Create<Packet>();
    p->AddHeader(ext);  // ext first (innermost)
    p->AddHeader(hdr);  // hdr on top (outermost)

    // 4. Broadcast
    SendPacket(p, Ipv4Address("255.255.255.255"), true);
    NS_LOG_INFO("SendRreq to " << dst << " rreqId=" << m_rreqIdSeq);
}

// ─── Task 10.2 — RecvRreq ────────────────────────────────────────────────────

void
DpcrProtocol::RecvRreq(Ptr<Packet> p, Ipv4Address sender)
{
    // 1. Parse headers trước (cần targetId để kiểm tra đích)
    Ptr<Packet> pkt = p->Copy();
    DpcrHeader  hdr;
    pkt->RemoveHeader(hdr);
    RreqExtHeader ext;
    pkt->RemoveHeader(ext);

    uint16_t    myId    = GetNodeId();
    Ipv4Address srcAddr = NodeIdToAddr(hdr.GetSenderId());

    if (hdr.GetTargetId() == myId)
    {
        RoutingTableEntry rev(srcAddr, sender, ext.hopCount + 1);
        m_routingTable.AddEntry(rev);
        NS_LOG_INFO("RecvRreq: I am destination, stored reverse route to "
                    << srcAddr << " via " << sender
                    << " hops=" << static_cast<int>(ext.hopCount + 1));

        NS_LOG_INFO("BCAST_RECV RREQ from=" << sender << " recver=" << GetLocalAddress()
                    << " rreqId=" << ext.rreqId);
        SendRrep(srcAddr, GetLocalAddress(), 0, sender);
        NS_LOG_INFO("RecvRreq: I am the destination, sending RREP back to " << sender
                    << " (rreqId=" << ext.rreqId
                    << " hops=0)");
        return;
    }

    {
        bool eligible = false;
        switch (m_clusterState.role)
        {
        case NodeRole::GO:
        {
            for (const auto& gm : m_clusterState.gmMembers)
                if (gm != sender) { eligible = true; break; }
            if (!eligible)
                for (const auto& no : m_clusterState.goList)
                    if (no != sender) { eligible = true; break; }
            break;
        }
        case NodeRole::GM:
        {
            for (const auto& go : m_clusterState.goList)
                if (go != sender) { eligible = true; break; }
            if (!eligible)
                for (const auto& nm : m_clusterState.nmSet)
                    if (nm != sender) { eligible = true; break; }
            break;
        }
        default:
            eligible = false;
            break;
        }

        if (!eligible)
        {
            NS_LOG_INFO("RecvRreq: no eligible forward neighbor (role="
                        << static_cast<int>(m_clusterState.role)
                        << "), dropping RREQ " << ext.rreqId);
            NS_LOG_INFO("BCAST_RECV RREQ from=" << sender << " recver=" << GetLocalAddress()
                        << " rreqId=" << ext.rreqId);
            return;
        }
    }

    RreqCacheKey key;
    key.sourceId = srcAddr; // pseudo-address nhất quán từ senderId 16-bit
    key.rreqId   = ext.rreqId;

    bool shouldForward = m_rreqCache.UpdateEntry(key, ext.hopCount, sender);

    RoutingTableEntry reverseEntry;
    bool hasReverse = m_routingTable.LookupRoute(srcAddr, reverseEntry);
    if (!hasReverse || (ext.hopCount + 1) < reverseEntry.hopCount)
    {
        RoutingTableEntry newReverse(srcAddr, sender, ext.hopCount + 1);
        m_routingTable.AddEntry(newReverse);
        NS_LOG_INFO("RecvRreq: installed reverse route to " << srcAddr
                    << " via " << sender
                    << " hops=" << static_cast<int>(ext.hopCount + 1));
    }

    if (!shouldForward)
    {
        NS_LOG_INFO("RecvRreq: RREQ " << ext.rreqId
                    << " from " << sender
                    << " hop=" << static_cast<int>(ext.hopCount)
                    << " already processed, dropping");
        NS_LOG_INFO("BCAST_RECV RREQ from=" << sender << " recver=" << GetLocalAddress()
                    << " rreqId=" << ext.rreqId);
        return;
    }

    if (ext.hopCount >= DPCR_MAX_HOP_COUNT)
    {
        NS_LOG_WARN("RecvRreq: hop limit reached (" << static_cast<int>(ext.hopCount)
                    << "), dropping RREQ rreqId=" << ext.rreqId
                    << " src=" << srcAddr);
        return;
    }

    RreqExtHeader fwdExt;
    fwdExt.rreqId   = ext.rreqId;
    fwdExt.hopCount = ext.hopCount + 1;

    DpcrHeader fwdHdr(MessageType::RREQ, hdr.GetSenderId(), hdr.GetTargetId());

    Ptr<Packet> fwdPkt = Create<Packet>();
    fwdPkt->AddHeader(fwdExt);
    fwdPkt->AddHeader(fwdHdr);


    SendPacket(fwdPkt, Ipv4Address("255.255.255.255"), true);
    NS_LOG_INFO("RecvRreq: forwarding RREQ " << ext.rreqId
                << " src=" << srcAddr
                << " hop=" << static_cast<int>(fwdExt.hopCount));
    NS_LOG_INFO("BCAST_RECV RREQ from=" << sender << " recver=" << GetLocalAddress()
                << " rreqId=" << ext.rreqId);
}

// ─── Task 10.3 — SendRrep ────────────────────────────────────────────────────

void
DpcrProtocol::SendRrep(Ipv4Address src, Ipv4Address dst, uint8_t hopCount, Ipv4Address replyTo)
{
    uint16_t dstId = static_cast<uint16_t>(dst.Get() & 0xFFFF);
    uint16_t srcId = static_cast<uint16_t>(src.Get() & 0xFFFF);

    RrepExtHeader ext;
    ext.hopCount = hopCount;

    DpcrHeader hdr(MessageType::RREP, dstId, srcId); // sender=this(dst), target=src

    Ptr<Packet> p = Create<Packet>();
    p->AddHeader(ext);
    p->AddHeader(hdr);


    // Unicast toward the reverse path
    SendPacket(p, replyTo, false);
    NS_LOG_INFO("SendRrep to " << replyTo
                << " (src=" << src << " hops=" << static_cast<int>(hopCount) << ")");
}

// ─── Task 10.3 — RecvRrep ────────────────────────────────────────────────────

void
DpcrProtocol::RecvRrep(Ptr<Packet> p, Ipv4Address sender)
{
    Ptr<Packet>   pkt = p->Copy();
    DpcrHeader    hdr;
    pkt->RemoveHeader(hdr);
    RrepExtHeader ext;
    pkt->RemoveHeader(ext);

    Ipv4Address rrepSrc = NodeIdToAddr(hdr.GetSenderId()); // RREQ dest
    Ipv4Address rrepDst = NodeIdToAddr(hdr.GetTargetId()); // RREQ source
    uint16_t    myId    = GetNodeId();

    // 2. Are we the final RREP destination (= original RREQ source)?
    if (hdr.GetTargetId() == myId)
    {
        RoutingTableEntry entry(rrepSrc, sender, ext.hopCount + 1);
        m_routingTable.AddEntry(entry);

        NS_LOG_INFO("RecvRrep: route to " << rrepSrc
                    << " via " << sender
                    << " hops=" << static_cast<int>(ext.hopCount + 1));

        // Clear the in-flight RREQ suppression for this destination
        m_pendingRreq.erase(rrepSrc);

        // Dequeue and forward any packets waiting for this destination
        PendingQueueEntry pqe;
        while (m_pendingQueue.Contains(rrepSrc))
        {
            if (m_pendingQueue.Dequeue(rrepSrc, pqe))
            {
                NS_LOG_INFO("RecvRrep: dequeued packet for " << rrepSrc);
                if (pqe.payload)
                {
                    Ptr<Ipv4Route> route = Create<Ipv4Route>();
                    route->SetDestination(rrepSrc);
                    route->SetGateway(sender); // next hop vừa học được qua RREP
                    route->SetSource(GetLocalAddress());
                    if (m_ipv4)
                        for (uint32_t i = 1; i < m_ipv4->GetNInterfaces(); ++i)
                        { route->SetOutputDevice(m_ipv4->GetNetDevice(i)); break; }

                    if (!pqe.ucb.IsNull())
                    {
                        pqe.ucb(route, pqe.payload, pqe.ipHeader);
                    }
                    else
                    {
                        Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
                        if (l3)
                        {
                            l3->Send(pqe.payload, GetLocalAddress(), rrepSrc,
                                     pqe.ipHeader.GetProtocol(), nullptr);
                        }
                    }
                    NS_LOG_INFO("RecvRrep: forwarded queued DATA to " << rrepSrc
                                << " via " << sender);
                }
            }
        }
        return;
    }

    RoutingTableEntry fwdEntry;
    bool hasRoute = m_routingTable.LookupRoute(rrepDst, fwdEntry);

    if (hasRoute)
    {
        RoutingTableEntry rrepEntry(rrepSrc, sender, ext.hopCount + 1);
        m_routingTable.AddEntry(rrepEntry);
        NS_LOG_INFO("RecvRrep: installed route to " << rrepSrc
                    << " via " << sender
                    << " hops=" << static_cast<int>(ext.hopCount + 1));

        if (ext.hopCount >= DPCR_MAX_HOP_COUNT)
        {
            NS_LOG_WARN("RecvRrep: hop limit reached (" << static_cast<int>(ext.hopCount)
                        << "), dropping RREP src=" << rrepSrc
                        << " dst=" << rrepDst);
            return;
        }

        RrepExtHeader fwdExt;
        fwdExt.hopCount = ext.hopCount + 1;

        DpcrHeader fwdHdr(MessageType::RREP, hdr.GetSenderId(), hdr.GetTargetId());

        Ptr<Packet> fwdPkt = Create<Packet>();
        fwdPkt->AddHeader(fwdExt);
        fwdPkt->AddHeader(fwdHdr);

        SendPacket(fwdPkt, fwdEntry.nextHopId, false);
        NS_LOG_INFO("RecvRrep: forwarding RREP toward " << rrepDst
                    << " via " << fwdEntry.nextHopId
                    << " hops=" << static_cast<int>(fwdExt.hopCount));
    }
    else
    {
        NS_LOG_WARN("RecvRrep: no reverse route to " << rrepDst << ", dropping RREP");
    }
}

// ─── Route Maintenance stubs ─────────────────────────────────────────────────

void
DpcrProtocol::OnMacRetryExceeded(Ipv4Address nextHop)
{
    NS_LOG_WARN("OnMacRetryExceeded: link to " << nextHop
                << " failed, deleted routes via it");

    std::vector<Ipv4Address> affectedDests = m_routingTable.GetDestinationsVia(nextHop);

    m_routingTable.DeleteEntriesVia(nextHop);

    NS_LOG_INFO("OnMacRetryExceeded: removed " << affectedDests.size()
                << " route(s) via " << nextHop);

    for (const Ipv4Address& dst : affectedDests)
    {
        // Tim prevHop (node da gui goi nay den X) de loai tru khoi V_local
        Ipv4Address prevHop;
        auto phIt = m_prevHopMap.find(dst);
        if (phIt != m_prevHopMap.end())
            prevHop = phIt->second;

        if (m_pendingQueue.Contains(dst))
        {
            PendingQueueEntry pqe;
            if (m_pendingQueue.Dequeue(dst, pqe))
            {
                NS_LOG_INFO("OnMacRetryExceeded: starting local repair for dst=" << dst
                            << " (has pending packet)");
                StartLocalRepair(dst, pqe, nextHop, prevHop);
            }
        }
        else
        {
            NS_LOG_INFO("OnMacRetryExceeded: starting local repair for dst=" << dst
                        << " (no pending packet)");
            StartLocalRepair(dst, PendingQueueEntry{}, nextHop, prevHop);
        }
    }
}
// ─── Task 13.1 — StartLocalRepair ────────────────────────────────────────────

void
DpcrProtocol::StartLocalRepair(Ipv4Address dst, const PendingQueueEntry& pqe,
                                Ipv4Address failedHop, Ipv4Address prevHop)
{
    NS_LOG_FUNCTION(this << dst << failedHop << prevHop);

    if (IsNeighbor(dst))
    {
        NS_LOG_INFO("StartLocalRepair: D=" << dst
                    << " is a direct neighbor — delivering directly");
        if (pqe.payload)
        {
            Ptr<Ipv4Route> route = Create<Ipv4Route>();
            route->SetDestination(dst);
            route->SetGateway(dst);
            route->SetSource(GetLocalAddress());
            if (m_ipv4)
                for (uint32_t i = 1; i < m_ipv4->GetNInterfaces(); ++i)
                { route->SetOutputDevice(m_ipv4->GetNetDevice(i)); break; }

            if (!pqe.ucb.IsNull())
                pqe.ucb(route, pqe.payload, pqe.ipHeader);
            else
            {
                Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
                if (l3)
                    l3->Send(pqe.payload, GetLocalAddress(), dst,
                             pqe.ipHeader.GetProtocol(), nullptr);
            }
        }
        else
        {
            NS_LOG_DEBUG("StartLocalRepair: dst=" << dst
                         << " is neighbor but no payload — skipping metrics");
        }
        return;
    }

    size_t vLocalSize = 0;
    for (const Ipv4Address& nb : m_clusterState.nmSet)
        if (nb != failedHop && nb != prevHop) ++vLocalSize;
    for (const Ipv4Address& nb : m_clusterState.goList)
        if (nb != failedHop && nb != prevHop) ++vLocalSize;
    if (m_clusterState.role == NodeRole::GO)
    {
        for (const Ipv4Address& nb : m_clusterState.gmMembers)
            if (nb != failedHop && nb != prevHop) ++vLocalSize;
    }
    if (m_clusterState.role == NodeRole::ORPHAN)
    {
        for (const Ipv4Address& nb : m_clusterState.neighbors)
            if (nb != failedHop && nb != prevHop) ++vLocalSize;
    }

    NS_LOG_INFO("StartLocalRepair: dst=" << dst
                << " failedHop=" << failedHop
                << " prevHop=" << prevHop
                << " V_local_size=" << vLocalSize);

    if (vLocalSize == 0)
    {
        NS_LOG_INFO("StartLocalRepair: V_local empty — sending RERR immediately");
        SendRerr(dst, pqe.payload, pqe.ipHeader.GetProtocol());
        return;
    }

    auto timerIt = m_localRepairTimers.find(dst);
    if (timerIt != m_localRepairTimers.end())
        Simulator::Cancel(timerIt->second);

    auto stateIt = m_localRepairState.find(dst);
    if (stateIt != m_localRepairState.end() && stateIt->second.payload)
    {
        NS_LOG_WARN("StartLocalRepair: overwriting in-flight repair for dst=" << dst
                    << " uid=" << stateIt->second.payload->GetUid()
                    << " — old payload dropped");
    }

    LocalRepairState lrs;
    lrs.payload   = pqe.payload;
    lrs.ipHeader  = pqe.ipHeader;
    lrs.ucb       = pqe.ucb;
    lrs.failedHop = failedHop;
    m_localRepairState[dst] = lrs;

    // Gui LOCAL_RREQ broadcast (TTL=1 — RecvLocalRreq khong re-forward)
    ++m_rreqIdSeq;
    uint16_t targetId = static_cast<uint16_t>(dst.Get() & 0xFFFF);
    RreqExtHeader ext;
    ext.rreqId   = m_rreqIdSeq;
    ext.hopCount = 0;
    DpcrHeader hdr(MessageType::LOCAL_RREQ, GetNodeId(), targetId);
    Ptr<Packet> pkt = Create<Packet>();
    pkt->AddHeader(ext);
    pkt->AddHeader(hdr);
    SendPacket(pkt, Ipv4Address("255.255.255.255"), true);
    NS_LOG_INFO("StartLocalRepair: sent LOCAL_RREQ for dst=" << dst
                << " rreqId=" << m_rreqIdSeq);

    EventId ev = Simulator::Schedule(m_microTimeout,
                                     &DpcrProtocol::LocalRepairTimeout,
                                     this, dst, failedHop);
    m_localRepairTimers[dst] = ev;
}

// ─── Task 13.1 — RecvLocalRreq ───────────────────────────────────────────────

void
DpcrProtocol::RecvLocalRreq(Ptr<Packet> p, Ipv4Address sender)
{
    NS_LOG_FUNCTION(this << sender);

    Ptr<Packet>   pkt = p->Copy();
    DpcrHeader    hdr;
    pkt->RemoveHeader(hdr);
    RreqExtHeader ext;
    pkt->RemoveHeader(ext);

    Ipv4Address dst = NodeIdToAddr(hdr.GetTargetId());

    NS_LOG_INFO("RecvLocalRreq: from=" << sender
                << " seeking dst=" << dst
                << " rreqId=" << ext.rreqId);

    RoutingTableEntry entry;
    if (m_routingTable.LookupRoute(dst, entry))
    {
        uint16_t myId = GetNodeId();

        RrepExtHeader rrepExt;
        rrepExt.hopCount = static_cast<uint8_t>(entry.hopCount + 1);

        DpcrHeader rrepHdr(MessageType::LOCAL_RREP, myId, hdr.GetTargetId());

        Ptr<Packet> lrrep = Create<Packet>();
        lrrep->AddHeader(rrepExt);
        lrrep->AddHeader(rrepHdr);


        SendPacket(lrrep, sender, false);
        NS_LOG_INFO("RecvLocalRreq: have route to dst=" << dst
                    << " via " << entry.nextHopId
                    << " hops=" << entry.hopCount
                    << " — sending LOCAL_RREP to " << sender);
    }
    else
    {
        NS_LOG_DEBUG("RecvLocalRreq: no route to dst=" << dst << ", dropping");
    }
}
// ─── Task 13.2 — RecvLocalRrep ───────────────────────────────────────────────

void
DpcrProtocol::RecvLocalRrep(Ptr<Packet> p, Ipv4Address sender)
{
    NS_LOG_FUNCTION(this << sender);

    Ptr<Packet>   pkt = p->Copy();
    DpcrHeader    hdr;
    pkt->RemoveHeader(hdr);
    RrepExtHeader ext;
    pkt->RemoveHeader(ext);

    Ipv4Address dst = NodeIdToAddr(hdr.GetTargetId());

    NS_LOG_INFO("RecvLocalRrep: from=" << sender
                << " dst=" << dst
                << " hops=" << static_cast<int>(ext.hopCount));

    auto timerIt = m_localRepairTimers.find(dst);
    if (timerIt != m_localRepairTimers.end())
    {
        Simulator::Cancel(timerIt->second);
        m_localRepairTimers.erase(dst);
        NS_LOG_INFO("RecvLocalRrep: cancelled micro-timeout timer for dst=" << dst);
    }

    LocalRepairState lrs;
    auto lrsIt = m_localRepairState.find(dst);
    if (lrsIt != m_localRepairState.end())
    {
        lrs = lrsIt->second;
        m_localRepairState.erase(lrsIt);
    }

    RoutingTableEntry entry(dst, sender, ext.hopCount);
    m_routingTable.AddEntry(entry);
    NS_LOG_INFO("RecvLocalRrep: installed route to " << dst
                << " via " << sender
                << " hops=" << static_cast<int>(ext.hopCount)
                << " (local repair success)");

    auto forwardPkt = [&](Ptr<Packet> payload,
                          const Ipv4Header& ipHdr,
                          const Ipv4RoutingProtocol::UnicastForwardCallback& ucb)
    {
        if (!payload) return;
        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetDestination(dst);
        route->SetGateway(sender);
        route->SetSource(GetLocalAddress());
        if (m_ipv4)
            for (uint32_t i = 1; i < m_ipv4->GetNInterfaces(); ++i)
            { route->SetOutputDevice(m_ipv4->GetNetDevice(i)); break; }

        if (!ucb.IsNull())
        {
            ucb(route, payload, ipHdr);
        }
        else
        {
            Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
            if (l3)
                l3->Send(payload, GetLocalAddress(), dst,
                         ipHdr.GetProtocol(), nullptr);
        }
    };

    // 7a. Forward payload gốc từ LocalRepairState (đã dequeue trước khi repair bắt đầu)
    if (lrs.payload)
    {
        NS_LOG_INFO("RecvLocalRrep: forwarding repair payload for dst=" << dst
                    << " via " << sender);
        forwardPkt(lrs.payload, lrs.ipHeader, lrs.ucb);
    }

    // 7b. Flush thêm bất kỳ packet nào đến trong lúc repair đang chạy
    PendingQueueEntry pqe;
    while (m_pendingQueue.Contains(dst))
    {
        if (m_pendingQueue.Dequeue(dst, pqe))
        {
            NS_LOG_INFO("RecvLocalRrep: dequeuing queued packet for dst=" << dst
                        << " and forwarding via " << sender);
            forwardPkt(pqe.payload, pqe.ipHeader, pqe.ucb);
        }
        else
        {
            break;
        }
    }
}
// ─── Task 13.3 — LocalRepairTimeout ─────────────────────────────────────────

void
DpcrProtocol::LocalRepairTimeout(Ipv4Address dst, Ipv4Address failedHop)
{
    NS_LOG_FUNCTION(this << dst << failedHop);

    // Lấy payload và protocol từ LocalRepairState trước khi xóa
    Ptr<Packet> payload;
    uint8_t     protocol = 0;
    auto lrsIt = m_localRepairState.find(dst);
    if (lrsIt != m_localRepairState.end())
    {
        payload  = lrsIt->second.payload;
        protocol = lrsIt->second.ipHeader.GetProtocol();
    }

    // Clean up timer and repair state
    m_localRepairTimers.erase(dst);
    m_localRepairState.erase(dst);

    NS_LOG_WARN("LocalRepairTimeout: local repair failed for dst=" << dst
                << " failedHop=" << failedHop);

    // Record failure metric — chi khi co payload thuc su.
    // LocalRepairTimeout co the fire cho pqe rong (no pending packet).
    if (m_metrics && payload)
    {
        m_metrics->OnLocalRepairFailed();
    }

    // Req 8.5: piggyback payload into RERR and send toward source
    SendRerr(dst, payload, protocol);
}

// ─── Task 13.3 — SendRerr ────────────────────────────────────────────────────

void
DpcrProtocol::SendRerr(Ipv4Address dst, Ptr<Packet> piggybackPayload, uint8_t protocol)
{
    NS_LOG_FUNCTION(this << dst);

    // Tìm upstream node — node đã gửi gói DATA về dst đến node này.
    auto phIt = m_prevHopMap.find(dst);
    if (phIt == m_prevHopMap.end())
    {
        // Không có upstream → node này là source gốc của packet.
        // Intermediate node luôn có m_prevHopMap[dst] (điền tại RouteInput).
        // Thay vì drop, re-enqueue payload và phát RREQ mới để tìm route khác.
        NS_LOG_WARN("SendRerr: no upstream for dst=" << dst
                    << " — treating self as source, re-enqueueing payload");
        if (piggybackPayload)
        {
            Ipv4Header ipHdr;
            ipHdr.SetProtocol(protocol);
            ipHdr.SetSource(GetLocalAddress());
            ipHdr.SetDestination(dst);

            PendingQueueEntry pqe(dst,
                                  piggybackPayload->Copy(),
                                  ipHdr,
                                  Ipv4RoutingProtocol::UnicastForwardCallback(),
                                  Simulator::Now());
            m_pendingQueue.Enqueue(pqe);
        }
        m_pendingRreq.erase(dst);
        SendRreq(dst);
        return;
    }
    Ipv4Address upstream = phIt->second;

    uint16_t dstId = static_cast<uint16_t>(dst.Get() & 0xFFFF);

    // Build packet:
    //   [DpcrHeader][protocol:1B][payload bytes]
    // Prefix 1 byte protocol number trước payload để RecvRerr tại source
    // có thể reconstruct ipHeader.protocol khi re-enqueue.
    // Nếu không có payload, chỉ gửi 1 byte protocol=0 (sentinel "no payload").
    Ptr<Packet> p = Create<Packet>();
    if (piggybackPayload)
    {
        p = piggybackPayload->Copy();
    }

    // Prefix: [protocol:1B] trước payload
    uint8_t protoBuf[1] = { protocol };
    Ptr<Packet> protoPkt = Create<Packet>(protoBuf, 1);
    protoPkt->AddAtEnd(p);
    p = protoPkt;

    DpcrHeader hdr(MessageType::RERR, GetNodeId(), dstId);
    p->AddHeader(hdr);

    NS_LOG_INFO("SendRerr: dst=" << dst
                << " upstream=" << upstream
                << " protocol=" << static_cast<int>(protocol)
                << " payloadBytes="
                << (piggybackPayload ? piggybackPayload->GetSize() : 0));

    uint32_t excludeBytes = piggybackPayload ? piggybackPayload->GetSize() : 0;
    SendPacket(p, upstream, false, excludeBytes);
}

// ─── Task 13.3 — RecvRerr ────────────────────────────────────────────────────

void
DpcrProtocol::RecvRerr(Ptr<Packet> p, Ipv4Address sender)
{
    NS_LOG_FUNCTION(this << sender);

    // Parse RERR header; remaining bytes are the piggybacked payload
    Ptr<Packet> pkt = p->Copy();
    DpcrHeader  hdr;
    pkt->RemoveHeader(hdr);

    // hdr.GetTargetId() encodes the destination D that became unreachable
    Ipv4Address dst = NodeIdToAddr(hdr.GetTargetId());

    NS_LOG_INFO("RecvRerr: from=" << sender
                << " dst=" << dst
                << " payloadBytes=" << pkt->GetSize());

    // Xóa tất cả route đi qua failedHop — không chỉ route đến dst.
    // Nguyên nhân RERR là link đến failedHop bị đứt; mọi route dùng cùng
    // next hop đó đều stale và sẽ gây silent drop nếu không xóa ngay.
    // Lookup failedHop từ routing table trước khi xóa entry đó.
    // So sánh: OnMacRetryExceeded() gọi DeleteEntriesVia(nextHop) — đây cũng
    // phải làm tương tự để nhất quán.
    RoutingTableEntry failedEntry;
    if (m_routingTable.LookupRoute(dst, failedEntry))
    {
        Ipv4Address failedHop = failedEntry.nextHopId;
        NS_LOG_INFO("RecvRerr: deleting all routes via failedHop=" << failedHop
                    << " (triggered by unreachable dst=" << dst << ")");
        m_routingTable.DeleteEntriesVia(failedHop);
    }
    else
    {
        // Route đến dst đã bị xóa trước đó (ví dụ: Hard Flush) — xóa phòng thủ.
        m_routingTable.DeleteEntry(dst);
    }

    // Kiểm tra xem node này có phải là src gốc (người khởi tạo DATA) không.
    // Nếu có upstream → forward RERR tiếp về upstream.
    // Nếu không có upstream → node này là src gốc → re-enqueue payload.
    auto phIt = m_prevHopMap.find(dst);
    if (phIt != m_prevHopMap.end())
    {
        Ipv4Address upstream = phIt->second;

        // Forward RERR unicast về upstream
        Ptr<Packet> fwdPkt = pkt->GetSize() > 0 ? pkt->Copy() : Create<Packet>();
        uint16_t    dstId  = static_cast<uint16_t>(dst.Get() & 0xFFFF);
        DpcrHeader  fwdHdr(MessageType::RERR, GetNodeId(), dstId);
        fwdPkt->AddHeader(fwdHdr);

        uint32_t excludeBytes = (pkt->GetSize() > 1) ? (pkt->GetSize() - 1) : 0;
        SendPacket(fwdPkt, upstream, false, excludeBytes);
        NS_LOG_INFO("RecvRerr: forwarding RERR toward upstream=" << upstream
                    << " for dst=" << dst);

        // Xoa entry sau khi forward — upstream da duoc thong bao, entry nay
        // khong con valid. Neu co packet moi cho dst sau nay, RouteInput()
        // se cap nhat lai m_prevHopMap[dst] voi upstream moi dung.
        // Giu lai entry cu co the khien SendRerr() forward RERR sai huong
        // neu route moi fail truoc khi RouteInput() duoc goi.
        m_prevHopMap.erase(dst);
    }
    else
    {
        // Node này là src gốc — re-enqueue payload để thử lại route discovery.
        // Req 8.6, 8.7: re-enqueue piggybacked payload into PendingQueue.
        // Format payload trong RERR: [protocol:1B][raw DATA bytes]
        if (pkt->GetSize() > 1)
        {
            // Đọc 1 byte protocol prefix
            uint8_t protoBuf[1] = { 0 };
            pkt->CopyData(protoBuf, 1);
            uint8_t protocol = protoBuf[0];
            pkt->RemoveAtStart(1); // bỏ byte protocol prefix

            // Reconstruct ipHeader với protocol đúng
            Ipv4Header ipHdr;
            ipHdr.SetProtocol(protocol);
            ipHdr.SetSource(GetLocalAddress());
            ipHdr.SetDestination(dst);

            // Re-enqueue với ipHeader đầy đủ — ucb null (source node dùng l3->Send)
            PendingQueueEntry pqe(dst, pkt,
                                  ipHdr,
                                  Ipv4RoutingProtocol::UnicastForwardCallback(),
                                  Simulator::Now());
            m_pendingQueue.Enqueue(pqe);
            NS_LOG_INFO("RecvRerr: I am the source, re-enqueued payload for dst=" << dst
                        << " protocol=" << static_cast<int>(protocol));
        }

        // Xóa pending RREQ suppression để có thể phát RREQ mới
        m_pendingRreq.erase(dst);

        // Phát RREQ mới để tìm lại route
        SendRreq(dst);
    }
}

// ─── Hard Flush stubs ────────────────────────────────────────────────────────

void
DpcrProtocol::ScheduleHardFlush()
{
    // Cancel any previously scheduled flush before re-arming
    if (m_hardFlushTimer.IsRunning())
    {
        m_hardFlushTimer.Cancel();
    }
    m_hardFlushTimer.SetFunction(&DpcrProtocol::DoHardFlush, this);
    m_hardFlushTimer.Schedule(m_tCycle);
    NS_LOG_INFO("ScheduleHardFlush: next flush in " << m_tCycle.GetSeconds()
                << "s (after cycle " << m_hardFlushCycle << ")");
}

void
DpcrProtocol::DoHardFlush()
{
    NS_LOG_FUNCTION(this);

    // Double-buffering: KHÔNG xóa m_clusterState (main) ngay.
    // Main cluster state giữ nguyên → routing tiếp tục bình thường trong T_setup.
    // Shadow state được reset sạch để thu thập thông tin cụm mới.
    // Swap shadow→main và Flush RT sẽ diễn ra trong ComputeNM() sau T_setup.

    NS_LOG_INFO("DoHardFlush: cycle=" << m_hardFlushCycle
                << " node=" << GetLocalAddress()
                << " — main state kept, shadow reset for new cycle");

    // Cancel orphan backoff timer neu dang chay — neu de chay qua Hard Flush,
    // OrphanBackoffExpired() se ghi de shadow.role = GO sau khi shadow da duoc
    // reset va StartClusterSetup() da gan role moi, gay ra state corruption.
    Simulator::Cancel(m_orphanBackoffEvent);

    // Reset shadow buffer để thu thập thông tin cụm mới trong T_setup
    m_shadowState.Reset();

    // Xoa RREQ cache va in-flight set — cac entry cu ky truoc la stale
    m_rreqCache.Clear();
    m_pendingRreq.clear();

    // Xoa prevHop map — moi entry deu stale sau Hard Flush vi routing table
    // se bi flush trong ComputeNM(). Giu lai cac entry nay co the khien
    // SendRerr() forward RERR ve upstream sai (upstream da thay doi chu ky moi).
    m_prevHopMap.clear();

    // Reset MAC retry counters — topology co the thay doi hoan toan sau flush
    // (dac biet trong mobility). Giu lai counter cu khien node moi vao vung phu
    // bi escalate local repair ngay sau 1 fail thay vi kMax fail.
    m_macRetryCount.clear();

    // Danh dau pending packets cho chu ky moi va tang cycleRetryCount.
    // Entry nao da thu >= 3 chu ky ma van khong co route → xoa (coi node mat mang).
    m_pendingQueue.MarkWaitingNewCycle();
    auto droppedUids = m_pendingQueue.PruneExpiredEntries(3);
    if (!droppedUids.empty())
    {
        NS_LOG_INFO("DoHardFlush: pruned " << droppedUids.size()
                    << " pending entries after max cycle retries");
    }

    // Advance cycle counter (metrics ghi nhan sau khi flush that su trong ComputeNM)
    ++m_hardFlushCycle;

    // Khoi dong cluster-setup cho chu ky moi
    StartClusterSetup();

    // Arm next flush
    ScheduleHardFlush();
}

// ─── Getters ─────────────────────────────────────────────────────────────────


// ─── Helpers ─────────────────────────────────────────────────────────────────

Ipv4Address
DpcrProtocol::GetLocalAddress() const
{
    if (!m_ipv4)
    {
        NS_LOG_WARN("GetLocalAddress: m_ipv4 is null — returning 0.0.0.0");
        return Ipv4Address::GetAny();
    }
    // Return address of interface 1 (loopback is index 0)
    if (m_ipv4->GetNInterfaces() > 1)
        return m_ipv4->GetAddress(1, 0).GetLocal();
    NS_LOG_WARN("GetLocalAddress: no data interface yet (NInterfaces="
                << m_ipv4->GetNInterfaces() << ") — returning 0.0.0.0");
    return Ipv4Address::GetAny();
}

uint16_t
DpcrProtocol::GetNodeId() const
{
    Ipv4Address addr = GetLocalAddress();
    return static_cast<uint16_t>(addr.Get() & 0xFFFF);
}

Ipv4Address
DpcrProtocol::NodeIdToAddr(uint16_t id) const
{
    // Derive subnet prefix from this node's own address + mask, rather than
    // hardcoding 0x0A000000 (10.0.0.0/8).  Hardcoding breaks any subnet whose
    // upper 16 bits differ from 10.0.x.x (e.g. 10.1.0.0/16 would reconstruct
    // 10.0.0.x instead of 10.1.0.x).
    //
    // Strategy: read interface-1 address and mask, compute network base, then
    // OR in the 16-bit id supplied by the caller.  This is consistent with
    // GetNodeId() which strips exactly the lower 16 bits of the local address.
    if (m_ipv4 && m_ipv4->GetNInterfaces() > 1)
    {
        Ipv4InterfaceAddress iface = m_ipv4->GetAddress(1, 0);
        uint32_t base = iface.GetLocal().Get() & iface.GetMask().Get();
        return Ipv4Address(base | static_cast<uint32_t>(id));
    }
    // Fallback (should not be reached in normal operation): keep legacy behaviour.
    return Ipv4Address(static_cast<uint32_t>(0x0A000000u | static_cast<uint32_t>(id)));
}

bool
DpcrProtocol::IsNeighbor(Ipv4Address addr) const
{
    return m_clusterState.neighbors.count(addr) > 0;
}

void
DpcrProtocol::SendPacket(Ptr<Packet> p, Ipv4Address dst, bool broadcast, uint32_t excludeBytes)
{
    NS_LOG_FUNCTION(this << dst << broadcast);
    if (!m_socket)
    {
        NS_LOG_WARN("DpcrProtocol::SendPacket: no socket available");
        return;
    }
    if (broadcast)
    {
        if (m_metrics)
        {
            uint32_t controlSize = (p->GetSize() > excludeBytes) ? (p->GetSize() - excludeBytes) : 0;
            m_metrics->OnControlBytesSent(controlSize + 8 + 20); // UDP(8) + IP(20)
        }
        m_socket->SendTo(p, 0, InetSocketAddress(Ipv4Address("255.255.255.255"), DPCR_PORT));
    }
    else
    {
        // Unicast control packet (RREP, RERR, ...) luôn gửi đến 1-hop neighbor.
        // Bypass routing stack hoàn toàn qua Ipv4L3Protocol::SendWithHeader +
        // Ipv4Route tạo tay, tránh RouteOutput drop khi RT chưa có entry cho dst.
        Ptr<Ipv4L3Protocol> l3 = m_ipv4 ? m_ipv4->GetObject<Ipv4L3Protocol>() : nullptr;
        if (l3 && m_ipv4->GetNInterfaces() > 1)
        {
            // Đóng gói UDP header thủ công
            UdpHeader udpHdr;
            udpHdr.SetSourcePort(DPCR_PORT);
            udpHdr.SetDestinationPort(DPCR_PORT);
            Ptr<Packet> pkt = p->Copy();
            pkt->AddHeader(udpHdr);

            // Route tạo tay: gateway = dst (1-hop neighbor, không qua RT)
            Ptr<Ipv4Route> route = Create<Ipv4Route>();
            route->SetDestination(dst);
            route->SetGateway(dst);
            route->SetSource(GetLocalAddress());
            route->SetOutputDevice(m_ipv4->GetNetDevice(1));

            // IP header
            Ipv4Header ipHdr;
            ipHdr.SetSource(GetLocalAddress());
            ipHdr.SetDestination(dst);
            ipHdr.SetProtocol(17); // UDP
            ipHdr.SetTtl(64);
            ipHdr.SetPayloadSize(pkt->GetSize());

            // Đo sau khi thêm đủ UDP + IP header
            if (m_metrics)
            {
                uint32_t controlSize = (pkt->GetSize() > excludeBytes) ? (pkt->GetSize() - excludeBytes) : 0;
                m_metrics->OnControlBytesSent(controlSize + 20); // pkt đã có UDP(8), thêm IP(20)
            }

            // SendWithHeader bypass routing stack, gọi thẳng SendRealOut
            l3->SendWithHeader(pkt, ipHdr, route);
        }
        else
        {
            // Fallback nếu l3 chưa sẵn sàng
            if (m_metrics)
            {
                uint32_t controlSize = (p->GetSize() > excludeBytes) ? (p->GetSize() - excludeBytes) : 0;
                m_metrics->OnControlBytesSent(controlSize + 8 + 20);
            }
            m_socket->SendTo(p, 0, InetSocketAddress(dst, DPCR_PORT));
        }
    }
}

void
DpcrProtocol::RecvPacket(Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << socket);
    Address srcAddr;
    Ptr<Packet> p = socket->RecvFrom(srcAddr);
    if (!p)
        return;

    InetSocketAddress inetSrc = InetSocketAddress::ConvertFrom(srcAddr);
    Ipv4Address sender = inetSrc.GetIpv4();

    // Track sender as a known neighbor (ghi vào shadow để tích lũy trong T_setup)
    m_shadowState.neighbors.insert(sender);

    // Parse DpcrHeader to dispatch
    DpcrHeader hdr;
    Ptr<Packet> copy = p->Copy();
    if (copy->RemoveHeader(hdr) == 0)
    {
        NS_LOG_WARN("DpcrProtocol::RecvPacket: packet too short to parse header");
        return;
    }

    if (!hdr.IsValid())
    {
        NS_LOG_WARN("DpcrProtocol::RecvPacket: invalid frame type "
                    << static_cast<int>(static_cast<uint8_t>(hdr.GetType())));
        return;
    }

    switch (hdr.GetType())
    {
        case MessageType::SETUP_GO:
            RecvSetupGo(p, sender);
            break;
        case MessageType::SETUP_GM:
            RecvSetupGm(p, sender);
            break;
        case MessageType::RREQ:
            RecvRreq(p, sender);
            break;
        case MessageType::RREP:
            RecvRrep(p, sender);
            break;
        case MessageType::RERR:
            RecvRerr(p, sender);
            break;
        case MessageType::LOCAL_RREQ:
            RecvLocalRreq(p, sender);
            break;
        case MessageType::LOCAL_RREP:
            RecvLocalRrep(p, sender);
            break;
        default:
            NS_LOG_WARN("DpcrProtocol::RecvPacket: unhandled message type");
            break;
    }
}

void
DpcrProtocol::RegisterMacCallback(Ptr<NetDevice> dev)
{
    Ptr<WifiNetDevice> wifiDev = DynamicCast<WifiNetDevice>(dev);
    if (!wifiDev)
    {
        NS_LOG_WARN("RegisterMacCallback: not a WifiNetDevice, MAC callback not registered");
        return;
    }
    Ptr<WifiMac> mac = wifiDev->GetMac();
    if (!mac)
    {
        NS_LOG_WARN("RegisterMacCallback: no WifiMac found, MAC callback not registered");
        return;
    }
    bool ok = mac->TraceConnectWithoutContext(
        "DroppedMpdu",
        MakeCallback(&DpcrProtocol::OnMacDroppedMpdu, this));
    if (!ok)
    {
        NS_LOG_ERROR("RegisterMacCallback: failed to connect DroppedMpdu trace source");
    }
    else
    {
        NS_LOG_INFO("RegisterMacCallback: connected DroppedMpdu trace on interface");
    }

    // Đăng ký PromiscReceiveCallback để lấy Addr2 (immediate MAC sender) từ mỗi frame.
    // SetPromiscReceiveCallback callback có signature:
    //   bool(Ptr<NetDevice>, Ptr<const Packet>, uint16_t, const Address& src,
    //        const Address& dst, PacketType)
    // trong đó src = Addr2 = MAC của node vừa gửi frame này đến node hiện tại.
    wifiDev->SetPromiscReceiveCallback(
        MakeCallback(&DpcrProtocol::OnPromiscRx, this));
}

void
DpcrProtocol::OnMacDroppedMpdu(WifiMacDropReason /*reason*/, Ptr<const WifiMpdu> mpdu)
{
    if (!mpdu)
        return;

    // Chỉ xét data frame — control/management frame drop (RREP, RERR, ACK...)
    // không phản ánh link quality của data path và không nên trigger local repair.
    const WifiMacHeader& hdr = mpdu->GetHeader();
    if (!hdr.IsData() && !hdr.IsQosData())
    {
        NS_LOG_DEBUG("OnMacDroppedMpdu: ignoring non-data frame drop (type="
                     << static_cast<int>(hdr.GetType()) << ")");
        return;
    }

    OnMacTxFailed(mpdu);
}

bool
DpcrProtocol::OnPromiscRx(Ptr<NetDevice>        dev,
                           Ptr<const Packet>     /*pkt*/,
                           uint16_t              /*protocol*/,
                           const Address&        src,
                           const Address&        /*dst*/,
                           NetDevice::PacketType /*pktType*/)
{
    // src = Addr2 từ MAC frame = immediate sender MAC,
    // đúng cho mọi multi-hop path (không phụ thuộc vào IP header).
    if (!Mac48Address::IsMatchingType(src))
        return false;

    Mac48Address senderMac = Mac48Address::ConvertFrom(src);

    // Lưu MAC sender cuối cùng theo NetDevice để RouteInput tra ngay sau.
    m_lastMacSender[GetPointer(dev)] = senderMac;

    // Cập nhật MAC→IP mapping qua ArpCache::LookupInverse nếu chưa có.
    if (m_macToIpMap.find(senderMac) == m_macToIpMap.end())
    {
        Ptr<Ipv4L3Protocol> l3 = m_ipv4 ? m_ipv4->GetObject<Ipv4L3Protocol>() : nullptr;
        if (l3)
        {
            uint32_t ifIdx = dev->GetIfIndex();
            if (ifIdx < m_ipv4->GetNInterfaces())
            {
                Ptr<Ipv4Interface> iface = l3->GetInterface(ifIdx);
                Ptr<ArpCache> arpCache = iface ? iface->GetArpCache() : nullptr;
                if (arpCache)
                {
                    auto entries = arpCache->LookupInverse(senderMac);
                    if (!entries.empty() && entries.front()->IsAlive())
                    {
                        Ipv4Address senderIp = entries.front()->GetIpv4Address();
                        m_macToIpMap[senderMac] = senderIp;
                        NS_LOG_DEBUG("OnPromiscRx: mapped " << senderMac
                                     << " → " << senderIp);
                    }
                }
            }
        }
    }

    NS_LOG_DEBUG("OnPromiscRx: dev=" << dev->GetIfIndex()
                 << " senderMac=" << senderMac);
    return false; // Không consume packet — để IP stack tiếp tục bình thường
}

void
DpcrProtocol::OnMacTxFailed(Ptr<const WifiMpdu> mpdu)
{
    if (!mpdu)
    {
        return;
    }

    // Extract destination MAC address from the MPDU header
    Mac48Address destMac = mpdu->GetHeader().GetAddr1();

    // Refresh MAC→IP mapping from ARP cache using known neighbors
    UpdateMacToIpMap();

    auto it = m_macToIpMap.find(destMac);
    if (it == m_macToIpMap.end())
    {
        NS_LOG_DEBUG("OnMacTxFailed: MAC " << destMac
                     << " not resolved to any neighbor IP, ignoring");
        return;
    }
    Ipv4Address nextHop = it->second;

    // Increment retry count for this next hop (Req 7.1, 7.2)
    m_macRetryCount[nextHop]++;
    NS_LOG_DEBUG("OnMacTxFailed: nextHop=" << nextHop
                 << " retryCount=" << m_macRetryCount[nextHop]
                 << " kMax=" << m_kMax);

    if (m_macRetryCount[nextHop] >= m_kMax)
    {
        m_macRetryCount[nextHop] = 0; // Reset counter before escalating
        OnMacRetryExceeded(nextHop);
    }
}

void
DpcrProtocol::UpdateMacToIpMap()
{
    if (!m_ipv4)
    {
        return;
    }
    // Use Ipv4L3Protocol::GetInterface() to reach each ARP cache via
    // the public Ipv4Interface::GetArpCache() API.
    // (ArpL3Protocol::FindCache() is private in NS3 3.41.)
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    if (!l3)
    {
        return;
    }
    for (uint32_t i = 0; i < m_ipv4->GetNInterfaces(); ++i)
    {
        Ptr<Ipv4Interface> iface = l3->GetInterface(i);
        if (!iface)
        {
            continue;
        }
        Ptr<ArpCache> cache = iface->GetArpCache();
        if (!cache)
        {
            continue;
        }
        // For each known neighbor, look up its ARP entry and map MAC→IP
        for (const Ipv4Address& neighbor : m_clusterState.neighbors)
        {
            ArpCache::Entry* entry = cache->Lookup(neighbor);
            if (entry && entry->IsAlive())
            {
                Mac48Address mac = Mac48Address::ConvertFrom(entry->GetMacAddress());
                m_macToIpMap[mac] = neighbor;
            }
        }
    }
}

// ─── DpcrHelper ──────────────────────────────────────────────────────────────

DpcrHelper::DpcrHelper()
{
    m_agentFactory.SetTypeId("ns3::dpcr::DpcrProtocol");
}

DpcrHelper*
DpcrHelper::Copy() const
{
    return new DpcrHelper(*this);
}

Ptr<Ipv4RoutingProtocol>
DpcrHelper::Create(Ptr<Node> node) const
{
    Ptr<DpcrProtocol> agent = m_agentFactory.Create<DpcrProtocol>();
    node->AggregateObject(agent);
    return agent;
}

void
DpcrHelper::Set(const std::string& name, const AttributeValue& value)
{
    m_agentFactory.Set(name, value);
}

int64_t
DpcrHelper::AssignStreams(NodeContainer c, int64_t stream)
{
    int64_t currentStream = stream;
    for (auto it = c.Begin(); it != c.End(); ++it)
    {
        Ptr<Node> node = *it;
        Ptr<Ipv4>  ipv4 = node->GetObject<Ipv4>();
        if (ipv4)
        {
            Ptr<Ipv4RoutingProtocol> proto = ipv4->GetRoutingProtocol();
            Ptr<DpcrProtocol>        dpcr  = DynamicCast<DpcrProtocol>(proto);
            if (dpcr)
            {
                dpcr->AssignRngStream(currentStream++);
            }
        }
    }
    return currentStream;
}

} // namespace dpcr
} // namespace ns3
