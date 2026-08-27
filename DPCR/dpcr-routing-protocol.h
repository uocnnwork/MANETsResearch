#pragma once

#include "dpcr-packet.h"
#include "dpcr-pending-queue.h"
#include "dpcr-routing-table.h"
#include "metrics-collector.h"

#include <ns3/arp-cache.h>
#include <ns3/event-id.h>
#include <ns3/inet-socket-address.h>
#include <ns3/ipv4-address.h>
#include <ns3/ipv4-routing-helper.h>
#include <ns3/ipv4-routing-protocol.h>
#include <ns3/mac48-address.h>
#include <ns3/net-device.h>
#include <ns3/node-container.h>
#include <ns3/nstime.h>
#include <ns3/object-factory.h>
#include <ns3/packet.h>
#include <ns3/ptr.h>
#include <ns3/random-variable-stream.h>
#include <ns3/socket.h>
#include <ns3/timer.h>
#include <ns3/wifi-mac.h>
#include <ns3/wifi-mpdu.h>
#include <ns3/wifi-net-device.h>

#include <cstdint>
#include <list>
#include <map>
#include <set>

namespace ns3
{

class Ipv4;

namespace dpcr
{

// ─── Node Role ──────────────────────────────────────────────────────────────

enum class NodeRole
{
    GO,     ///< Group Owner: trưởng cụm
    GM,     ///< Group Member: thành viên cụm
    ORPHAN, ///< Mồ côi: chưa tìm được GO
};

// ─── ClusterState ────────────────────────────────────────────────────────────

/**
 * \brief Trạng thái cụm của một node DPCR.
 */
struct ClusterState
{
    NodeRole              role{NodeRole::GM};
    std::set<Ipv4Address> goList;    ///< GO_List(v): các GO nghe thấy
    std::set<Ipv4Address> gmMembers; ///< GM(v): thành viên trực thuộc (chỉ có nghĩa khi role==GO)
    std::set<Ipv4Address> nmSet;     ///< NM(v): GM biên giới liên cụm (chỉ có nghĩa khi role==GM)
                                     ///<   = {u∈V_GM | GO_List(u) \ GO_List(v) ≠ ∅}
    std::set<Ipv4Address> neighbors; ///< N(v): tất cả láng giềng đang nghe thấy

    /// Xoa sach hoan toan — dung sau ComputeNM() khi cluster moi da on dinh
    void Reset()
    {
        goList.clear();
        gmMembers.clear();
        nmSet.clear();
        neighbors.clear();
        neighborGoList.clear();
        role = NodeRole::GM;
    }

    /// Soft Reset — dung khi bat dau chu ky moi (tai t = k*T_cycle):
    /// Xoa trang thai cluster de tich luy moi trong T_setup.
    void SoftReset()
    {
        neighbors.clear();
        goList.clear();
        gmMembers.clear();
        nmSet.clear();
        neighborGoList.clear();
        role = NodeRole::GM;
    }

    /// neighborGoList[u] = GO_List(u) — danh sach GO ma lang gieng u biet
    /// Duoc cap nhat khi nhan SETUP_GM reply tu u (u dinh kem goList cua no)
    /// Dung trong ComputeNM de kiem tra GO_List(u) \ GO_List(v) != empty
    std::map<Ipv4Address, std::set<Ipv4Address>> neighborGoList;
};

// ─── RreqCache ───────────────────────────────────────────────────────────────

struct RreqCacheKey
{
    Ipv4Address sourceId;
    uint32_t    rreqId;

    bool operator<(const RreqCacheKey& o) const
    {
        if (sourceId < o.sourceId)
            return true;
        if (o.sourceId < sourceId)
            return false;
        return rreqId < o.rreqId;
    }

    bool operator==(const RreqCacheKey& o) const
    {
        return sourceId == o.sourceId && rreqId == o.rreqId;
    }
};

struct RreqCacheEntry
{
    uint8_t     hopCount{0xFF};          ///< Hop count tốt nhất đã thấy
    Ipv4Address prevHop;                 ///< Nút trước tốt nhất (reverse path)
    Time        timestamp{Seconds(0.0)}; ///< Thời điểm nhận lần cuối
};

/**
 * \brief LRU Cache lưu các RREQ đã xử lý.
 */
class RreqCache
{
  public:
    explicit RreqCache(size_t maxSize = 64);

    /// Trả về true nếu đây là RREQ chưa từng thấy.
    bool IsNew(const RreqCacheKey& key) const;

    /// Thêm hoặc cập nhật entry nếu hopCount cải thiện.
    /// Trả về true nếu cần forward (lần đầu hoặc hop tốt hơn).
    bool UpdateEntry(const RreqCacheKey& key, uint8_t hopCount, Ipv4Address prevHop);

    /// Tra cứu entry.
    bool Lookup(const RreqCacheKey& key, RreqCacheEntry& out) const;

    void Clear();
    size_t Size() const { return m_cache.size(); }

  private:
    size_t                                              m_maxSize;
    std::map<RreqCacheKey, RreqCacheEntry>              m_cache;
    std::list<RreqCacheKey>                             m_lruList;
    std::map<RreqCacheKey, std::list<RreqCacheKey>::iterator> m_lruIndex;

    void EvictLru(); // giải phóng bộ nhớ bằng cách loại bỏ phần tử theo thuật toán LRU (Least Recently Used - Ít được sử dụng gần đây nhất).
    void TouchKey(const RreqCacheKey& key); // đánh dấu rằng gói này vừa mới được hệ thống chạm tới
};

// ─── DpcrProtocol ────────────────────────────────────────────────────────────

/**
 * \brief Giao thức định tuyến DPCR — triển khai ns3::Ipv4RoutingProtocol.
 */
class DpcrProtocol : public Ipv4RoutingProtocol
{
  public:
    static TypeId GetTypeId();
    static const uint32_t DPCR_PORT; ///< = 655

    DpcrProtocol();
    ~DpcrProtocol() override;
    void DoDispose() override;
    void DoInitialize() override;

    // ─── Ipv4RoutingProtocol interface ───────────────────────────────────
    Ptr<Ipv4Route> RouteOutput(Ptr<Packet>             p,
                               const Ipv4Header&        header,
                               Ptr<NetDevice>           oif,
                               Socket::SocketErrno&    sockerr) override;

    bool RouteInput(Ptr<const Packet>              p,
                    const Ipv4Header&               header,
                    Ptr<const NetDevice>            idev,
                    const UnicastForwardCallback&   ucb,
                    const MulticastForwardCallback& mcb,
                    const LocalDeliverCallback&     lcb,
                    const ErrorCallback&            ecb) override;

    void NotifyInterfaceUp(uint32_t interface) override;
    void NotifyInterfaceDown(uint32_t interface) override;
    void NotifyAddAddress(uint32_t iface, Ipv4InterfaceAddress address) override;
    void NotifyRemoveAddress(uint32_t iface, Ipv4InterfaceAddress address) override;
    void SetIpv4(Ptr<Ipv4> ipv4) override;
    void PrintRoutingTable(Ptr<OutputStreamWrapper> stream,
                           Time::Unit unit = Time::S) const override;

    // ─── Cluster Setup ───────────────────────────────────────────────────
    void StartClusterSetup();
    void SendSetupGo();
    void RecvSetupGo(Ptr<Packet> p, Ipv4Address sender);
    void RecvSetupGm(Ptr<Packet> p, Ipv4Address sender);
    void EndPhase1();   ///< t=T_phase1: swap shadow→main, goi HandleOrphan
    void ComputeNM();   ///< t=T_phase1+T_phase2: Hard Flush + log cluster state
    void HandleOrphan();
    void OrphanBackoffExpired();

    // ─── Route Discovery ─────────────────────────────────────────────────
    void SendRreq(Ipv4Address dst);
    void RecvRreq(Ptr<Packet> p, Ipv4Address sender);
    void SendRrep(Ipv4Address src, Ipv4Address dst, uint8_t hopCount, Ipv4Address replyTo);
    void RecvRrep(Ptr<Packet> p, Ipv4Address sender);

    // ─── Route Maintenance ───────────────────────────────────────────────
    void OnMacRetryExceeded(Ipv4Address nextHop);
    void StartLocalRepair(Ipv4Address dst, const PendingQueueEntry& pqe,
                          Ipv4Address failedHop, Ipv4Address prevHop);
    void RecvLocalRreq(Ptr<Packet> p, Ipv4Address sender);
    void RecvLocalRrep(Ptr<Packet> p, Ipv4Address sender);
    void LocalRepairTimeout(Ipv4Address dst, Ipv4Address failedHop);
    void SendRerr(Ipv4Address dst, Ptr<Packet> piggybackPayload, uint8_t protocol);
    void RecvRerr(Ptr<Packet> p, Ipv4Address sender);

    // ─── Hard Flush ──────────────────────────────────────────────────────
    void ScheduleHardFlush();
    void DoHardFlush();

    // ─── Getters (cho test) ──────────────────────────────────────────────
    NodeRole                      GetRole()            const { return m_clusterState.role; }
    const std::set<Ipv4Address>&  GetGoList()          const { return m_clusterState.goList; }
    size_t                        GetPendingQueueSize() const { return m_pendingQueue.Size(); }

    void SetMetrics(Ptr<MetricsCollector> mc) { m_metrics = mc; }
    void AssignRngStream(int64_t stream)
    {
        if (m_rng) m_rng->SetStream(stream);
    }

  private:
    Ptr<Ipv4>             m_ipv4;
    Ptr<Socket>           m_socket;
    Ptr<MetricsCollector> m_metrics;
    Ptr<UniformRandomVariable> m_rng; ///< RNG for cluster setup

    // Cấu hình (NS3 attribute system)
    double   m_pGO{0.3};
    Time     m_tSetup{MilliSeconds(170)};  ///< Tong T_phase1+T_phase2 (dung boi DoHardFlush)
    Time     m_tPhase1{MilliSeconds(50)};  ///< Phase 1: GO/GM broadcast lan truyen xong
    Time     m_tPhase2{MilliSeconds(120)}; ///< Phase 2: orphan backoff toi da
    Time     m_tCycle{Seconds(30.0)};
    uint32_t m_kMax{3};
    uint32_t m_rreqCacheSize{64};
    Time     m_microTimeout{MilliSeconds(40)};
    double   m_cwMin{0.010};   ///< 10 ms (seconds)
    double   m_alpha{0.005};   ///< 5 ms per neighbor (seconds)

    // State
    ClusterState     m_clusterState;  ///< Main cluster state — dùng cho routing
    ClusterState     m_shadowState;   ///< Shadow buffer — thu thập trong T_setup, swap vào main khi kết thúc
    DpcrRoutingTable m_routingTable;
    DpcrPendingQueue m_pendingQueue{50};  ///< maxSize=50: đủ cho ~100 node đồng thời mất route
    RreqCache        m_rreqCache;

    // Timers
    Timer m_hardFlushTimer;
    // m_orphanBackoffEvent (EventId) duoc dung de cancel orphan backoff

    // RREQ sequence
    uint32_t m_rreqIdSeq{0};

    // Hard Flush cycle counter
    uint32_t m_hardFlushCycle{1};

    // Guard: Orphan handler chỉ chạy 1 lần/cycle
    bool m_orphanHandled{false};

    // MAC address → IP address mapping (populated from ARP cache for neighbor resolution)
    std::map<Mac48Address, Ipv4Address> m_macToIpMap;

    // MAC retry tracking: nextHop → retry_count
    std::map<Ipv4Address, uint32_t> m_macRetryCount;

    // Last MAC-layer sender seen per NetDevice — cập nhật bởi OnPromiscRx.
    // Key: raw pointer của NetDevice (dùng làm index nhẹ, không giữ ownership).
    // Dùng để populate m_prevHopMap với immediate upstream IP thay vì original source.
    std::map<const NetDevice*, Mac48Address> m_lastMacSender;

    // Destinations for which an RREQ is currently in-flight (to suppress duplicate RREQs)
    std::set<Ipv4Address> m_pendingRreq;

    // Local repair timers: dst → EventId
    std::map<Ipv4Address, EventId> m_localRepairTimers;
    EventId m_orphanBackoffEvent;   ///< EventId cua orphan backoff timer

    // Upstream node map: dst → prevHop (node da forward goi nay den X)
    // Dung trong StartLocalRepair de loai tru prevHop khoi V_local
    std::map<Ipv4Address, Ipv4Address> m_prevHopMap;

    // Local repair state: dst → {payload, failedHop}
    struct LocalRepairState
    {
        Ptr<Packet>  payload;
        Ipv4Header   ipHeader;   ///< IP header gốc của payload (để flush đúng sau recovery)
        Ipv4RoutingProtocol::UnicastForwardCallback ucb; ///< ucb gốc (null nếu từ RouteOutput)
        Ipv4Address  failedHop;
    };
    std::map<Ipv4Address, LocalRepairState> m_localRepairState;

    // Helpers
    Ipv4Address GetLocalAddress() const;
    uint16_t    GetNodeId()       const;
    /// Reconstruct full Ipv4Address from 16-bit node ID.
    /// Uses this node's own interface address + mask to derive the subnet prefix
    /// at runtime, so it is correct for any subnet (not just 10.0.0.0/8).
    Ipv4Address NodeIdToAddr(uint16_t id) const;
    bool        IsNeighbor(Ipv4Address addr) const;
    void        SendPacket(Ptr<Packet> p, Ipv4Address dst, bool broadcast, uint32_t excludeBytes = 0);
    void        RecvPacket(Ptr<Socket> socket);

    // Cross-layer: hook vào WifiMac
    void RegisterMacCallback(Ptr<NetDevice> dev);
    void OnMacTxFailed(Ptr<const WifiMpdu> mpdu);

    // Adapter: DroppedMpdu trace has signature (WifiMacDropReason, Ptr<const WifiMpdu>)
    void OnMacDroppedMpdu(WifiMacDropReason reason, Ptr<const WifiMpdu> mpdu);

    // Promiscuous receive callback — lấy Addr2 (immediate MAC sender) từ mỗi frame nhận được.
    // Signature khớp với NetDevice::PromiscReceiveCallback:
    //   bool(Ptr<NetDevice> dev, Ptr<const Packet> pkt, uint16_t protocol,
    //        const Address& src, const Address& dst, PacketType pktType)
    bool OnPromiscRx(Ptr<NetDevice>   dev,
                     Ptr<const Packet> pkt,
                     uint16_t          protocol,
                     const Address&    src,
                     const Address&    dst,
                     NetDevice::PacketType pktType);

    // Rebuild MAC→IP map from ARP cache using known neighbors
    void UpdateMacToIpMap();
};

// ─── DpcrHelper ──────────────────────────────────────────────────────────────

/**
 * \brief Helper để cài DpcrProtocol vào InternetStackHelper.
 */
class DpcrHelper : public Ipv4RoutingHelper
{
  public:
    DpcrHelper();
    DpcrHelper* Copy() const override;
    Ptr<Ipv4RoutingProtocol> Create(Ptr<Node> node) const override;
    void Set(const std::string& name, const AttributeValue& value);
    int64_t AssignStreams(NodeContainer c, int64_t stream);

  private:
    ObjectFactory m_agentFactory;
};

} // namespace dpcr
} // namespace ns3
