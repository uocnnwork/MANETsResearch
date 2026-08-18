#include "dpcr-routing-protocol.h"

#include <ns3/double.h>
#include <ns3/inet-socket-address.h>
#include <ns3/ipv4-l3-protocol.h>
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

NS_LOG_COMPONENT_DEFINE("DpcrProtocol");

namespace ns3
{
namespace dpcr
{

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
    // Cập nhật nếu hopCount tốt hơn
    if (hopCount < it->second.hopCount)
    {
        it->second.hopCount  = hopCount;
        it->second.prevHop   = prevHop;
        it->second.timestamp = Simulator::Now();
        TouchKey(key);
        return true; // shorter path → forward
    }
    TouchKey(key);
    return false; // không cải thiện → drop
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
      m_setupTimer(Timer::CANCEL_ON_DESTROY),
      m_orphanBackoffTimer(Timer::CANCEL_ON_DESTROY),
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
    m_setupTimer.Cancel();
    m_orphanBackoffTimer.Cancel();
    m_hardFlushTimer.Cancel();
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
        PendingQueueEntry pqe(dst, p->Copy(), Simulator::Now());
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
        ucb(route, p, header);
        return true;
    }

    // No route — enqueue and trigger route discovery
    NS_LOG_INFO("RouteInput: no route to " << dst << ", enqueuing and sending RREQ");
    Ptr<Packet> copy = p->Copy();
    PendingQueueEntry pqe(dst, copy, Simulator::Now());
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
    // Cluster state da duoc SoftReset trong DoHardFlush truoc khi goi ham nay.
    // Chi reset orphan guard — KHONG goi Reset() lai de tranh xoa shadowNeighbors.
    m_orphanHandled = false;

    // Sample RNG to decide initial role
    double r = m_rng->GetValue(0.0, 1.0);
    if (r <= m_pGO)
    {
        m_clusterState.role = NodeRole::GO;
        // GOs broadcast their role immediately
        Simulator::ScheduleNow(&DpcrProtocol::SendSetupGo, this);
    }
    else
    {
        m_clusterState.role = NodeRole::GM;
    }

    // After T_setup, compute border-GM set (and handle orphan if needed)
    Simulator::Schedule(m_tSetup, &DpcrProtocol::ComputeNM, this);

    NS_LOG_INFO("StartClusterSetup: node=" << GetLocalAddress()
                << " role=" << (m_clusterState.role == NodeRole::GO ? "GO" : "GM"));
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
    // Record this neighbor as a GO
    m_clusterState.goList.insert(sender);
    m_clusterState.neighbors.insert(sender); // defensive; RecvPacket already does this

    // Neu dang la ORPHAN va nhan duoc SETUP_GO hop le -> huy bo backoff timer,
    // chap nhan lam GM (Orphan(vi) = 0 theo method.md muc 2.3)
    if (m_clusterState.role == NodeRole::ORPHAN)
    {
        Simulator::Cancel(m_orphanBackoffEvent);
        m_clusterState.role = NodeRole::GM;
        NS_LOG_INFO("RecvSetupGo: ORPHAN -> GM (backoff cancelled), GO=" << sender);
    }

    // Reply with SETUP_GM unicast
    DpcrHeader reply(MessageType::SETUP_GM, GetNodeId(), 0);
    Ptr<Packet> rp = Create<Packet>();
    rp->AddHeader(reply);
    SendPacket(rp, sender, false);

    NS_LOG_INFO("RecvSetupGo from " << sender
                << ", goList size=" << m_clusterState.goList.size());
}

void
DpcrProtocol::RecvSetupGm(Ptr<Packet> /*p*/, Ipv4Address sender)
{
    // Only GOs keep a member list
    if (m_clusterState.role == NodeRole::GO)
    {
        m_clusterState.gmMembers.insert(sender);
    }
    NS_LOG_INFO("RecvSetupGm from " << sender
                << ", role=" << static_cast<int>(m_clusterState.role));
}

// 9.4
void
DpcrProtocol::ComputeNM()
{
    // === Deferred Hard Flush ===
    // Chi thuc hien khi day la chu ky thu 2 tro di (m_hardFlushCycle >= 2),
    // tuc la DoHardFlush() da duoc goi it nhat 1 lan truoc do.
    // Chu ky dau tien (m_hardFlushCycle==1): KHONG flush — routing table
    // vua duoc build trong T_setup dau tien, can giu lai de DATA di duoc.
    if (m_hardFlushCycle >= 2)
    {
        size_t flushed = m_routingTable.Flush();
        m_clusterState.shadowNeighbors.clear();
        NS_LOG_INFO("ComputeNM: Hard Flush executed, flushed=" << flushed << " RT entries");
        if (m_metrics)
            m_metrics->OnHardFlush(flushed);
    }
    else
    {
        NS_LOG_INFO("ComputeNM: cycle 1 — skipping Hard Flush (initial setup)");
    }

    m_clusterState.nmSet.clear();

    // nmSet = all GM neighbors (neighbors that are not themselves GOs)
    for (const Ipv4Address& u : m_clusterState.neighbors)
    {
        if (m_clusterState.goList.count(u) == 0)
            m_clusterState.nmSet.insert(u);
    }

    // A GM with no border neighbors is "silent" — it won't forward RREQs
    m_clusterState.isSilent =
        (m_clusterState.role == NodeRole::GM && m_clusterState.nmSet.empty());

    NS_LOG_INFO("ComputeNM: nmSet.size=" << m_clusterState.nmSet.size()
                << " isSilent=" << m_clusterState.isSilent);

    HandleOrphan();
}

// 9.5
void
DpcrProtocol::HandleOrphan()
{
    // Guard: only once per cycle
    if (m_orphanHandled)
        return;

    // Only a GM with no known GOs is an orphan
    if (m_clusterState.role != NodeRole::GM || !m_clusterState.goList.empty())
        return;

    m_orphanHandled          = true;
    m_clusterState.role      = NodeRole::ORPHAN;

    // Backoff = U(0, CW_min + α × |N(v)|)
    double maxBackoff = m_cwMin + m_alpha * static_cast<double>(m_clusterState.neighbors.size());
    double delay      = m_rng->GetValue(0.0, maxBackoff);

    // Cancel any stale orphan timer before scheduling a new one
    Simulator::Cancel(m_orphanBackoffEvent);
    m_orphanBackoffEvent = Simulator::Schedule(
        Seconds(delay), &DpcrProtocol::OrphanBackoffExpired, this);

    NS_LOG_INFO("HandleOrphan: node is orphan, backoff=" << delay << "s");
}

void
DpcrProtocol::OrphanBackoffExpired()
{
    m_clusterState.role = NodeRole::GO;
    SendSetupGo();
    NS_LOG_INFO("OrphanBackoffExpired: promoted to GO");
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

    // 3. Metrics
    if (m_metrics)
    {
        m_metrics->OnRreqSent();
        m_metrics->OnControlBytesSent(p->GetSize());
    }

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

    // 2. Kiểm tra xem node này có phải đích không TRƯỚC khi lọc V_tx.
    //    Node đích luôn phải trả lời RREP dù vai trò là gì (kể cả ORPHAN).
    //    "Pseudo-address" từ 16-bit senderId dùng nhất quán như khóa cache.
    uint16_t    myId    = GetNodeId();
    Ipv4Address srcAddr = NodeIdToAddr(hdr.GetSenderId());

    if (hdr.GetTargetId() == myId)
    {
        // Node này là đích — phản hồi RREP ngược về sender (previous hop)
        SendRrep(srcAddr, GetLocalAddress(), ext.hopCount + 1, sender);
        NS_LOG_INFO("RecvRreq: I am the destination, sending RREP back to " << sender
                    << " (rreqId=" << ext.rreqId
                    << " hops=" << static_cast<int>(ext.hopCount + 1) << ")");
        return;
    }

    // 3. Kiểm tra quyền chuyển tiếp — Req 6.2: V_tx = V_GO ∪ {GM | NM(v)≠∅}
    //    GM câm lặng (isSilent) và ORPHAN đều bị loại khỏi V_tx.
    if (!IsForwardEligible())
    {
        NS_LOG_INFO("RecvRreq: node not in V_tx (role="
                    << static_cast<int>(m_clusterState.role)
                    << " isSilent=" << m_clusterState.isSilent
                    << "), dropping RREQ " << ext.rreqId);
        return;
    }

    // 4. Kiểm tra RREQ Cache — Shorter Path Overwrite (Req 6.3, 6.4, 6.5)
    RreqCacheKey key;
    key.sourceId = srcAddr; // pseudo-address nhất quán từ senderId 16-bit
    key.rreqId   = ext.rreqId;

    bool shouldForward = m_rreqCache.UpdateEntry(key, ext.hopCount, sender);
    if (!shouldForward)
    {
        // Req 6.5: hop mới >= hop đã biết → drop để chống bão quảng bá
        NS_LOG_INFO("RecvRreq: RREQ " << ext.rreqId
                    << " from " << sender
                    << " hop=" << static_cast<int>(ext.hopCount)
                    << " not improving cached hop, dropping");
        return;
    }

    // 5. Req 6.3: Lưu đường lùi (reverse path) vào routing table để RREP
    //    có thể đi ngược về nguồn khi đến node trung gian.
    //    Entry: dest = srcAddr (RREQ originator), nextHop = sender (previous hop).
    //    Chỉ cài đặt nếu hop mới tốt hơn entry hiện tại.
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

    // 6. Req 6.3 / 6.4: Forward RREQ với hop count tăng thêm 1
    RreqExtHeader fwdExt;
    fwdExt.rreqId   = ext.rreqId;
    fwdExt.hopCount = ext.hopCount + 1;

    DpcrHeader fwdHdr(MessageType::RREQ, hdr.GetSenderId(), hdr.GetTargetId());

    Ptr<Packet> fwdPkt = Create<Packet>();
    fwdPkt->AddHeader(fwdExt);
    fwdPkt->AddHeader(fwdHdr);

    if (m_metrics)
        m_metrics->OnControlBytesSent(fwdPkt->GetSize());

    SendPacket(fwdPkt, Ipv4Address("255.255.255.255"), true);
    NS_LOG_INFO("RecvRreq: forwarding RREQ " << ext.rreqId
                << " src=" << srcAddr
                << " hop=" << static_cast<int>(fwdExt.hopCount));
}

// ─── Task 10.3 — SendRrep ────────────────────────────────────────────────────

void
DpcrProtocol::SendRrep(Ipv4Address src, Ipv4Address dst, uint8_t hopCount, Ipv4Address replyTo)
{
    // RREP header: sender = this node (dst of original RREQ), target = original RREQ source
    uint16_t dstId = static_cast<uint16_t>(dst.Get() & 0xFFFF);
    uint16_t srcId = static_cast<uint16_t>(src.Get() & 0xFFFF);

    RrepExtHeader ext;
    ext.hopCount = hopCount;

    DpcrHeader hdr(MessageType::RREP, dstId, srcId); // sender=this(dst), target=src

    Ptr<Packet> p = Create<Packet>();
    p->AddHeader(ext);
    p->AddHeader(hdr);

    if (m_metrics)
        m_metrics->OnControlBytesSent(p->GetSize());

    // Unicast toward the reverse path
    SendPacket(p, replyTo, false);
    NS_LOG_INFO("SendRrep to " << replyTo
                << " (src=" << src << " hops=" << static_cast<int>(hopCount) << ")");
}

// ─── Task 10.3 — RecvRrep ────────────────────────────────────────────────────

void
DpcrProtocol::RecvRrep(Ptr<Packet> p, Ipv4Address sender)
{
    // 1. Parse headers (DpcrHeader is still on the original packet)
    Ptr<Packet>   pkt = p->Copy();
    DpcrHeader    hdr;
    pkt->RemoveHeader(hdr);
    RrepExtHeader ext;
    pkt->RemoveHeader(ext);

    // RREP: sender field = node that generated the RREP (= RREQ destination)
    //       target field = original RREQ source (= final RREP destination)
    Ipv4Address rrepSrc = NodeIdToAddr(hdr.GetSenderId()); // RREQ dest
    Ipv4Address rrepDst = NodeIdToAddr(hdr.GetTargetId()); // RREQ source
    uint16_t    myId    = GetNodeId();

    // 2. Are we the final RREP destination (= original RREQ source)?
    if (hdr.GetTargetId() == myId)
    {
        // Install route to the node we originally wanted to reach
        RoutingTableEntry entry(rrepSrc, sender, ext.hopCount);
        m_routingTable.AddEntry(entry);

        NS_LOG_INFO("RecvRrep: route to " << rrepSrc
                    << " via " << sender
                    << " hops=" << static_cast<int>(ext.hopCount));

        // Clear the in-flight RREQ suppression for this destination
        m_pendingRreq.erase(rrepSrc);

        // Dequeue and forward any packets waiting for this destination
        PendingQueueEntry pqe;
        while (m_pendingQueue.Contains(rrepSrc))
        {
            if (m_pendingQueue.Dequeue(rrepSrc, pqe))
            {
                NS_LOG_INFO("RecvRrep: dequeued packet for " << rrepSrc);
            }
        }
        return;
    }

    // 3. Intermediate node — forward RREP toward the original RREQ source.
    //    We look in the RreqCache for the reverse-path next-hop stored when
    //    we forwarded the RREQ with sourceId == rrepDst.
    //    We don't know the exact rreqId here, so we fall back to the routing
    //    table which may already have a partial route, then try the cache with
    //    a sentinel rreqId scan.  The most reliable path is the routing table.
    RoutingTableEntry fwdEntry;
    bool hasRoute = m_routingTable.LookupRoute(rrepDst, fwdEntry);

    if (hasRoute)
    {
        // Forward RREP along the known reverse route
        RrepExtHeader fwdExt;
        fwdExt.hopCount = ext.hopCount;

        DpcrHeader fwdHdr(MessageType::RREP, hdr.GetSenderId(), hdr.GetTargetId());

        Ptr<Packet> fwdPkt = Create<Packet>();
        fwdPkt->AddHeader(fwdExt);
        fwdPkt->AddHeader(fwdHdr);

        if (m_metrics)
            m_metrics->OnControlBytesSent(fwdPkt->GetSize());

        SendPacket(fwdPkt, fwdEntry.nextHopId, false);
        NS_LOG_INFO("RecvRrep: forwarding RREP toward " << rrepDst
                    << " via " << fwdEntry.nextHopId);
    }
    else
    {
        // No reverse route — shouldn't happen in a well-formed network
        NS_LOG_WARN("RecvRrep: no reverse route to " << rrepDst << ", dropping RREP");
    }
}

// ─── Route Maintenance stubs ─────────────────────────────────────────────────

void
DpcrProtocol::OnMacRetryExceeded(Ipv4Address nextHop)
{
    NS_LOG_WARN("OnMacRetryExceeded: link to " << nextHop
                << " failed, deleted routes via it");

    // Snapshot all destinations routed via the failed hop BEFORE deletion (Req 7.3)
    std::vector<Ipv4Address> affectedDests = m_routingTable.GetDestinationsVia(nextHop);

    // Delete all routing entries that traverse the failed hop
    m_routingTable.DeleteEntriesVia(nextHop);

    NS_LOG_INFO("OnMacRetryExceeded: removed " << affectedDests.size()
                << " route(s) via " << nextHop);

    // Trigger local repair for each affected destination (Req 7.4)
    // StartLocalRepair is a stub implemented in Task 13
    for (const Ipv4Address& dst : affectedDests)
    {
        if (m_pendingQueue.Contains(dst))
        {
            // Dequeue the pending packet and pass it to StartLocalRepair
            PendingQueueEntry pqe;
            if (m_pendingQueue.Dequeue(dst, pqe))
            {
                NS_LOG_INFO("OnMacRetryExceeded: starting local repair for dst=" << dst
                            << " (has pending packet)");
                StartLocalRepair(dst, pqe.payload, nextHop);
            }
        }
        else
        {
            NS_LOG_INFO("OnMacRetryExceeded: starting local repair for dst=" << dst
                        << " (no pending packet)");
            StartLocalRepair(dst, nullptr, nextHop);
        }
    }
}
// ─── Task 13.1 — StartLocalRepair ────────────────────────────────────────────

void
DpcrProtocol::StartLocalRepair(Ipv4Address dst, Ptr<Packet> payload, Ipv4Address failedHop)
{
    NS_LOG_FUNCTION(this << dst << failedHop);

    // Req 8.1: If D ∈ N(X), deliver directly without re-discovery
    if (IsNeighbor(dst))
    {
        NS_LOG_INFO("StartLocalRepair: D=" << dst
                    << " is a direct neighbor — delivering directly");
        if (payload)
        {
            SendPacket(payload, dst, false);
        }
        if (m_metrics)
        {
            m_metrics->OnLocalRepairSuccess();
        }
        return;
    }

    // Req 8.2: D ∉ N(X) — save state, build V_local, send LOCAL_RREQ, start micro-timeout

    // Save repair state so LocalRepairTimeout can retrieve payload/failedHop
    LocalRepairState state;
    state.payload   = payload;
    state.failedHop = failedHop;
    m_localRepairState[dst] = state;

    // Cancel any existing repair timer for this destination
    auto timerIt = m_localRepairTimers.find(dst);
    if (timerIt != m_localRepairTimers.end())
    {
        Simulator::Cancel(timerIt->second);
    }

    // Build V_local = NM(X) ∪ NO(X)
    // NM(X) = m_clusterState.nmSet (border GMs)
    // NO(X) = m_clusterState.neighbors ∩ m_clusterState.goList (GO neighbors)
    // (We broadcast LOCAL_RREQ to all 1-hop neighbors; TTL=1 is enforced by
    //  the fact that RecvLocalRreq does NOT re-forward the packet.)
    size_t vLocalSize = m_clusterState.nmSet.size();
    for (const Ipv4Address& nb : m_clusterState.neighbors)
    {
        if (m_clusterState.goList.count(nb) > 0)
        {
            ++vLocalSize;
        }
    }
    NS_LOG_INFO("StartLocalRepair: dst=" << dst
                << " failedHop=" << failedHop
                << " V_local_size=" << vLocalSize);

    // Build LOCAL_RREQ packet
    ++m_rreqIdSeq;
    uint16_t targetId = static_cast<uint16_t>(dst.Get() & 0xFFFF);

    RreqExtHeader ext;
    ext.rreqId   = m_rreqIdSeq;
    ext.hopCount = 0;

    DpcrHeader hdr(MessageType::LOCAL_RREQ, GetNodeId(), targetId);

    Ptr<Packet> pkt = Create<Packet>();
    pkt->AddHeader(ext);
    pkt->AddHeader(hdr);

    if (m_metrics)
    {
        m_metrics->OnControlBytesSent(pkt->GetSize());
    }

    // Broadcast LOCAL_RREQ — only 1-hop neighbors receive it (TTL=1 semantic)
    SendPacket(pkt, Ipv4Address("255.255.255.255"), true);
    NS_LOG_INFO("StartLocalRepair: sent LOCAL_RREQ for dst=" << dst
                << " rreqId=" << m_rreqIdSeq);

    // Start micro-timeout timer
    EventId ev = Simulator::Schedule(m_microTimeout,
                                     &DpcrProtocol::LocalRepairTimeout,
                                     this, dst, payload, failedHop);
    m_localRepairTimers[dst] = ev;
}

// ─── Task 13.1 — RecvLocalRreq ───────────────────────────────────────────────

void
DpcrProtocol::RecvLocalRreq(Ptr<Packet> p, Ipv4Address sender)
{
    NS_LOG_FUNCTION(this << sender);

    // 1. Parse headers
    Ptr<Packet>   pkt = p->Copy();
    DpcrHeader    hdr;
    pkt->RemoveHeader(hdr);
    RreqExtHeader ext;
    pkt->RemoveHeader(ext);

    // 2. Determine the destination D being sought
    Ipv4Address dst = NodeIdToAddr(hdr.GetTargetId());

    NS_LOG_INFO("RecvLocalRreq: from=" << sender
                << " seeking dst=" << dst
                << " rreqId=" << ext.rreqId);

    // 3. If we have a route to D, reply with LOCAL_RREP unicast to sender (X)
    RoutingTableEntry entry;
    if (m_routingTable.LookupRoute(dst, entry))
    {
        uint16_t myId = GetNodeId();

        RrepExtHeader rrepExt;
        rrepExt.hopCount = static_cast<uint8_t>(entry.hopCount + 1);

        // LOCAL_RREP: sender=Z (us), target=D (destination being sought).
        // We encode D's ID in targetId so that X (the LOCAL_RREQ originator)
        // can identify which destination this reply covers without needing a
        // separate lookup.  X already knows the LOCAL_RREP came from Z because
        // the UDP source address carries Z's IP.
        DpcrHeader rrepHdr(MessageType::LOCAL_RREP, myId, hdr.GetTargetId());

        Ptr<Packet> lrrep = Create<Packet>();
        lrrep->AddHeader(rrepExt);
        lrrep->AddHeader(rrepHdr);

        if (m_metrics)
        {
            m_metrics->OnControlBytesSent(lrrep->GetSize());
        }

        SendPacket(lrrep, sender, false);
        NS_LOG_INFO("RecvLocalRreq: have route to dst=" << dst
                    << " via " << entry.nextHopId
                    << " hops=" << entry.hopCount
                    << " — sending LOCAL_RREP to " << sender);
    }
    else
    {
        // No route to D — drop silently
        NS_LOG_DEBUG("RecvLocalRreq: no route to dst=" << dst << ", dropping");
    }
}
// ─── Task 13.2 — RecvLocalRrep ───────────────────────────────────────────────

void
DpcrProtocol::RecvLocalRrep(Ptr<Packet> p, Ipv4Address sender)
{
    NS_LOG_FUNCTION(this << sender);

    // 1. Parse headers
    Ptr<Packet>   pkt = p->Copy();
    DpcrHeader    hdr;
    pkt->RemoveHeader(hdr);
    RrepExtHeader ext;
    pkt->RemoveHeader(ext);

    // 2. Reconstruct destination D from hdr.GetTargetId()
    //    RecvLocalRreq encodes D's 16-bit ID in the LOCAL_RREP targetId field.
    Ipv4Address dst = NodeIdToAddr(hdr.GetTargetId());

    NS_LOG_INFO("RecvLocalRrep: from=" << sender
                << " dst=" << dst
                << " hops=" << static_cast<int>(ext.hopCount));

    // 3. Cancel the micro-timeout timer for D (Req 8.4)
    auto timerIt = m_localRepairTimers.find(dst);
    if (timerIt != m_localRepairTimers.end())
    {
        Simulator::Cancel(timerIt->second);
        m_localRepairTimers.erase(timerIt);
        NS_LOG_INFO("RecvLocalRrep: cancelled micro-timeout timer for dst=" << dst);
    }

    // 4. Discard stale repair state
    m_localRepairState.erase(dst);

    // 5. Install / update route: D reachable via Z (sender), hopCount from LOCAL_RREP
    RoutingTableEntry entry(dst, sender, ext.hopCount);
    m_routingTable.AddEntry(entry);
    NS_LOG_INFO("RecvLocalRrep: installed route to " << dst
                << " via " << sender
                << " hops=" << static_cast<int>(ext.hopCount)
                << " (local repair success)");

    // 6. Metrics
    if (m_metrics)
    {
        m_metrics->OnLocalRepairSuccess();
    }

    // 7. Dequeue and resume any packets pending for D (Req 8.4: "tiếp tục truyền gói")
    PendingQueueEntry pqe;
    while (m_pendingQueue.Contains(dst))
    {
        if (m_pendingQueue.Dequeue(dst, pqe))
        {
            NS_LOG_INFO("RecvLocalRrep: dequeuing packet for dst=" << dst
                        << " and forwarding via " << sender);
            if (pqe.payload)
            {
                SendPacket(pqe.payload, sender, false);
            }
        }
        else
        {
            break; // safety: Dequeue returned false despite Contains
        }
    }
}
// ─── Task 13.3 — LocalRepairTimeout ─────────────────────────────────────────

void
DpcrProtocol::LocalRepairTimeout(Ipv4Address dst, Ptr<Packet> payload, Ipv4Address failedHop)
{
    NS_LOG_FUNCTION(this << dst << failedHop);

    // Clean up timer and repair state
    m_localRepairTimers.erase(dst);
    m_localRepairState.erase(dst);

    NS_LOG_WARN("LocalRepairTimeout: local repair failed for dst=" << dst
                << " failedHop=" << failedHop);

    // Record failure metric
    if (m_metrics)
    {
        m_metrics->OnLocalRepairFailed();
    }

    // Req 8.5: piggyback payload into RERR and send toward source
    SendRerr(dst, payload);
}

// ─── Task 13.3 — SendRerr ────────────────────────────────────────────────────

void
DpcrProtocol::SendRerr(Ipv4Address dst, Ptr<Packet> piggybackPayload)
{
    NS_LOG_FUNCTION(this << dst);

    uint16_t dstId = static_cast<uint16_t>(dst.Get() & 0xFFFF);

    // Build packet: start with payload copy (if any), then prepend RERR header
    Ptr<Packet> p = piggybackPayload ? piggybackPayload->Copy() : Create<Packet>();
    DpcrHeader hdr(MessageType::RERR, GetNodeId(), dstId);
    p->AddHeader(hdr);

    NS_LOG_INFO("SendRerr: dst=" << dst
                << " payloadBytes="
                << (piggybackPayload ? piggybackPayload->GetSize() : 0));

    // Broadcast RERR — source will receive it and re-enqueue the payload
    // (SendPacket already records OnControlBytesSent internally)
    SendPacket(p, Ipv4Address("255.255.255.255"), true);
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

    // Req 8.6, 8.7: re-enqueue piggybacked payload into PendingQueue.
    // DpcrPendingQueue::Enqueue() performs ID-based Overwrite automatically
    // when an entry with the same Dest_ID already exists.
    if (pkt->GetSize() > 0)
    {
        PendingQueueEntry pqe(dst, pkt, Simulator::Now());
        m_pendingQueue.Enqueue(pqe);
        NS_LOG_INFO("RecvRerr: re-enqueued payload for dst=" << dst);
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

    // Deferred Flush: CHUA xoa RT ngay.
    // RT cu van con hieu luc trong suot T_setup (400ms) de goi DATA tiep tuc
    // di duoc tren topology cu trong khi cluster moi dang hinh thanh.
    // Viec xoa RT that su duoc thuc hien trong ComputeNM() sau khi cluster
    // moi da on dinh tai t = k*T_cycle + T_setup.
    //   RT_u(t) = empty  tai  t = k*T_cycle + T_setup   (k in N)

    NS_LOG_INFO("DoHardFlush: cycle=" << m_hardFlushCycle
                << " node=" << GetLocalAddress()
                << " deferred — RT kept until ComputeNM()");

    // SoftReset: sao luu neighbors vao shadowNeighbors roi xoa,
    // xoa cluster state nhung de IsForwardEligible() dung shadowNeighbors
    // trong T_setup neu can (qua refNeighbors trong ComputeNM).
    m_clusterState.SoftReset();
    // Sau SoftReset, neighbors da duoc xoa (chi shadowNeighbors con)
    // — RecvPacket se tu dong them lai neighbors moi trong T_setup.

    // Xoa RREQ cache va in-flight set — cac entry cu ky truoc la stale
    m_rreqCache.Clear();
    m_pendingRreq.clear();

    // Danh dau pending packets cho chu ky moi
    m_pendingQueue.MarkWaitingNewCycle();

    // Advance cycle counter (metrics ghi nhan sau khi flush that su trong ComputeNM)
    ++m_hardFlushCycle;

    // Khoi dong cluster-setup cho chu ky moi
    StartClusterSetup();

    // Arm next flush
    ScheduleHardFlush();
}

// ─── Getters ─────────────────────────────────────────────────────────────────

size_t
DpcrProtocol::GetVtxSize() const
{
    // V_tx = GO nodes + GM nodes with NM != empty
    // TODO: Triển khai đầy đủ sau khi có cluster setup
    return 0;
}

bool
DpcrProtocol::IsForwardEligible() const
{
    // V_tx = V_GO ∪ {v ∈ V_GM | NM(v) ≠ ∅}  (Req 6.2)
    // ORPHAN không thuộc V_tx — chúng chưa ổn định vai trò cụm.
    switch (m_clusterState.role)
    {
        case NodeRole::GO:
            // GO luôn trong V_tx
            return true;
        case NodeRole::GM:
            // GM chỉ trong V_tx nếu có border neighbor (NM≠∅)
            // isSilent = (role==GM && nmSet.empty()), nên !isSilent ⟺ NM≠∅
            return !m_clusterState.isSilent;
        case NodeRole::ORPHAN:
            // ORPHAN không được forward RREQ
            return false;
        default:
            return false;
    }
}

// ─── Helpers ─────────────────────────────────────────────────────────────────

Ipv4Address
DpcrProtocol::GetLocalAddress() const
{
    if (!m_ipv4)
        return Ipv4Address::GetAny();
    // Return address of interface 1 (loopback is index 0)
    if (m_ipv4->GetNInterfaces() > 1)
        return m_ipv4->GetAddress(1, 0).GetLocal();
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
    // IPs are allocated from 10.0.0.0/8; the upper 16 bits are 10.0 = 0x0A00.
    // So Ipv4Address = 0x0A000000 | (uint32_t)id
    // This correctly reconstructs 10.0.0.1 from id=1, 10.0.0.2 from id=2, etc.
    return Ipv4Address(static_cast<uint32_t>(0x0A000000u | static_cast<uint32_t>(id)));
}

bool
DpcrProtocol::IsNeighbor(Ipv4Address addr) const
{
    return m_clusterState.neighbors.count(addr) > 0;
}

void
DpcrProtocol::SendPacket(Ptr<Packet> p, Ipv4Address dst, bool broadcast)
{
    NS_LOG_FUNCTION(this << dst << broadcast);
    if (!m_socket)
    {
        NS_LOG_WARN("DpcrProtocol::SendPacket: no socket available");
        return;
    }
    if (m_metrics)
    {
        m_metrics->OnControlBytesSent(p->GetSize());
    }
    if (broadcast)
    {
        m_socket->SendTo(p, 0, InetSocketAddress(Ipv4Address("255.255.255.255"), DPCR_PORT));
    }
    else
    {
        m_socket->SendTo(p, 0, InetSocketAddress(dst, DPCR_PORT));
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

    // Track sender as a known neighbor
    m_clusterState.neighbors.insert(sender);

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
}

void
DpcrProtocol::OnMacDroppedMpdu(WifiMacDropReason /*reason*/, Ptr<const WifiMpdu> mpdu)
{
    // Adapter: forward to OnMacTxFailed (drop reason is not used by DPCR)
    OnMacTxFailed(mpdu);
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
                // TODO: assign RNG streams in Task 9
                ++currentStream;
            }
        }
    }
    return currentStream;
}

} // namespace dpcr
} // namespace ns3
