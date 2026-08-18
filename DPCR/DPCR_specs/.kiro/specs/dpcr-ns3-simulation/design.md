# Tài liệu Thiết kế: DPCR NS3 Simulation

## Tổng quan

Tài liệu này mô tả kiến trúc kỹ thuật cho chương trình mô phỏng NS3 triển khai giao thức định tuyến **DPCR (Distributed Probabilistic Clustering Routing Protocol)** — Giao thức Định tuyến Phân cụm Phân tán Xác suất.

DPCR là giao thức định tuyến **reactive** (theo yêu cầu) cho mạng ad-hoc đa robot, tối ưu hóa hai mục tiêu chính:
1. **Giảm overhead broadcast** bằng cách thu hẹp tập node chuyển tiếp RREQ xuống $V_{tx} \subset V$
2. **Giảm độ trễ phục hồi tuyến** thông qua cơ chế Local Repair 1-hop trước khi dội lỗi về nguồn

Chương trình mô phỏng được xây dựng trên nền NS3 3.41, kế thừa mẫu thiết kế class-based của `AodvExample`, và triển khai `DpcrProtocol` như một `ns3::Ipv4RoutingProtocol` tùy chỉnh hoàn chỉnh.

### Phạm vi thiết kế

- **Ngôn ngữ**: C++17
- **Framework**: NS3 3.41 (YansWifi, AdhocWifiMac, MobilityHelper)
- **Kiến trúc**: Class-based, namespace `ns3::dpcr`
- **Cấu trúc file**: Tách biệt theo chức năng (packet, routing table, pending queue, metrics)
- **Test framework**: NS3 TestSuite + GoogleTest cho unit tests

---

## Kiến trúc

### Sơ đồ tổng thể Component

```mermaid
graph TB
    subgraph "dpcr.cc — Entry Point"
        DE[DpcrExample]
    end

    subgraph "dpcr-routing-protocol.h/.cc"
        DP[DpcrProtocol\n:Ipv4RoutingProtocol]
        CS[ClusterState]
        RC[RreqCache]
    end

    subgraph "dpcr-packet.h/.cc"
        DH[DpcrHeader\n:ns3::Header]
        MT[MessageType enum]
    end

    subgraph "dpcr-routing-table.h/.cc"
        RT[DpcrRoutingTable]
        RTE[RoutingTableEntry]
    end

    subgraph "dpcr-pending-queue.h/.cc"
        PQ[DpcrPendingQueue]
        PQE[PendingQueueEntry]
    end

    subgraph "metrics-collector.h/.cc"
        MC[MetricsCollector]
    end

    subgraph "NS3 Core"
        IP4[Ipv4RoutingProtocol]
        HDR[ns3::Header]
        SIM[Simulator]
        WIFI[YansWifiPhy\nAdhocWifiMac]
        MOB[MobilityHelper]
    end

    DE --> DP
    DE --> MC
    DP --> DH
    DP --> RT
    DP --> PQ
    DP --> CS
    DP --> RC
    DP --> MC
    DP -.->|kế thừa| IP4
    DH -.->|kế thừa| HDR
    DE --> WIFI
    DE --> MOB
    DE --> SIM
```

### Cấu trúc file project

```
scratch/DPCR/
├── dpcr.cc                          # Entry point, class DpcrExample
├── dpcr-routing-protocol.h          # Header: DpcrProtocol, ClusterState, RreqCache
├── dpcr-routing-protocol.cc         # Impl: toàn bộ logic giao thức
├── dpcr-packet.h                    # Header: MessageType enum, DpcrHeader
├── dpcr-packet.cc                   # Impl: Serialize/Deserialize
├── dpcr-routing-table.h             # Header: RoutingTableEntry, DpcrRoutingTable
├── dpcr-routing-table.cc            # Impl: Add/Lookup/Delete/Clear/Flush
├── dpcr-pending-queue.h             # Header: PendingQueueEntry, DpcrPendingQueue
├── dpcr-pending-queue.cc            # Impl: Enqueue/Dequeue/Overwrite/Evict
├── metrics-collector.h              # Header: MetricsCollector
├── metrics-collector.cc             # Impl: Thu thập và xuất CSV
└── test/
    ├── dpcr-test-header.cc          # Test round-trip DpcrHeader
    ├── dpcr-test-queue.cc           # Test ID-based overwrite PendingQueue
    ├── dpcr-test-flush.cc           # Test Hard Flush RoutingTable
    ├── dpcr-test-vtx.cc             # Test |V_tx| < |V|
    ├── dpcr-test-rreq.cc            # Test RREQ drop / Shorter Path Overwrite
    └── dpcr-test-cluster.cc         # Test phân phối GO% trên 100 seed
```

### Luồng khởi động mô phỏng

```mermaid
sequenceDiagram
    participant main
    participant DE as DpcrExample
    participant DP as DpcrProtocol
    participant SIM as Simulator

    main->>DE: Configure(argc, argv)
    main->>DE: Run()
    DE->>DE: CreateNodes()
    DE->>DE: CreateDevices()
    DE->>DE: InstallInternetStack()
    Note over DE,DP: DpcrHelper → InternetStackHelper.SetRoutingHelper()
    DE->>DP: SetIpv4() (NS3 callback)
    DP->>DP: Khởi tạo ClusterState cho node
    DE->>DE: InstallApplications()
    DE->>SIM: Simulator::Stop(totalTime)
    DE->>SIM: Simulator::Run()
    SIM-->>DE: Simulator::Destroy()
    DE->>DE: Report(cout)
```

---

## Các Component và Interface

### 2.1 Class `DpcrExample` — dpcr.cc

Đóng gói toàn bộ logic setup mô phỏng, tương đương `AodvExample`.

```cpp
class DpcrExample
{
public:
    DpcrExample();
    bool Configure(int argc, char** argv);
    void Run();
    void Report(std::ostream& os);

private:
    // Tham số cấu hình
    uint32_t  m_size;           // Số node (mặc định: 20)
    double    m_totalTime;      // Thời gian mô phỏng (mặc định: 100s)
    double    m_pGO;            // Xác suất GO (mặc định: 0.3)
    double    m_tCycle;         // Chu kỳ Hard Flush (mặc định: 30s)
    bool      m_pcap;           // Bật PCAP trace
    bool      m_printRoutes;    // Bật in bảng định tuyến
    std::string m_mobility;     // "constant" hoặc "waypoint"

    // Mạng
    NodeContainer          m_nodes;
    NetDeviceContainer     m_devices;
    Ipv4InterfaceContainer m_interfaces;

    Ptr<MetricsCollector> m_metrics;

    void CreateNodes();
    void CreateDevices();
    void InstallInternetStack();
    void InstallApplications();
    void SetupMobility(NodeContainer& nodes);
};
```

**Tham số dòng lệnh được hỗ trợ:**

| Tham số | Kiểu | Mặc định | Mô tả |
|---|---|---|---|
| `--size` | uint32 | 20 | Số lượng node |
| `--time` | double | 100.0 | Thời gian mô phỏng (giây) |
| `--pGO` | double | 0.3 | Xác suất một node tự chọn vai trò GO |
| `--cycle` | double | 30.0 | Chu kỳ Hard Flush (giây) |
| `--pcap` | bool | false | Bật ghi PCAP trace |
| `--printRoutes` | bool | false | Bật in bảng định tuyến và trạng thái cụm |
| `--mobility` | string | "constant" | Mô hình di động: `"constant"` hoặc `"waypoint"` |

**Hành vi chính của `InstallInternetStack()`:**
- Tạo `DpcrHelper`, set attribute `P_GO`, `T_Cycle`
- Gọi `InternetStackHelper.SetRoutingHelper(dpcrHelper)` rồi `.Install(m_nodes)`
- Gán địa chỉ IP `10.0.0.0/8`
- Nếu `m_printRoutes`: dump cluster state tại `T_setup`, dump routing table tại `T_setup + 2s` và mỗi `T_cycle`

**Hành vi của `Report()`:**
- In bảng tóm tắt metrics DPCR ra `stdout` bao gồm: tổng RREQ, overhead bytes, PDR, độ trễ E2E trung bình, Local Repair thành công/thất bại, số lần Hard Flush

---

### 2.2 Class `DpcrProtocol` — dpcr-routing-protocol.h/.cc

Lớp giao thức định tuyến chính, kế thừa `ns3::Ipv4RoutingProtocol`.

```cpp
namespace ns3 {
namespace dpcr {

class DpcrProtocol : public Ipv4RoutingProtocol
{
public:
    static TypeId GetTypeId();
    static const uint32_t DPCR_PORT;  // = 655

    DpcrProtocol();
    ~DpcrProtocol() override;
    void DoDispose() override;
    void DoInitialize() override;

    // ===== Ipv4RoutingProtocol interface =====
    Ptr<Ipv4Route> RouteOutput(Ptr<Packet> p,
                               const Ipv4Header& header,
                               Ptr<NetDevice> oif,
                               Socket::SocketErrno& sockerr) override;
    bool RouteInput(Ptr<const Packet> p,
                    const Ipv4Header& header,
                    Ptr<const NetDevice> idev,
                    const UnicastForwardCallback& ucb,
                    const MulticastForwardCallback& mcb,
                    const LocalDeliverCallback& lcb,
                    const ErrorCallback& ecb) override;
    void NotifyInterfaceUp(uint32_t interface) override;
    void NotifyInterfaceDown(uint32_t interface) override;
    void NotifyAddAddress(uint32_t iface, Ipv4InterfaceAddress address) override;
    void NotifyRemoveAddress(uint32_t iface, Ipv4InterfaceAddress address) override;
    void SetIpv4(Ptr<Ipv4> ipv4) override;
    void PrintRoutingTable(Ptr<OutputStreamWrapper> stream,
                           Time::Unit unit = Time::S) const override;

    // ===== Cluster Setup =====
    void StartClusterSetup();
    void SendSetupGo();
    void RecvSetupGo(Ptr<Packet> p, Ipv4Address sender);
    void RecvSetupGm(Ptr<Packet> p, Ipv4Address sender);
    void ComputeNM();
    void HandleOrphan();
    void OrphanBackoffExpired();

    // ===== Route Discovery =====
    void SendRreq(Ipv4Address dst);
    void RecvRreq(Ptr<Packet> p, Ipv4Address sender);
    void SendRrep(Ipv4Address src, Ipv4Address dst, uint8_t hopCount,
                  Ipv4Address replyTo);
    void RecvRrep(Ptr<Packet> p, Ipv4Address sender);

    // ===== Route Maintenance =====
    void OnMacRetryExceeded(Ipv4Address nextHop);
    void StartLocalRepair(Ipv4Address dst, Ptr<Packet> payload,
                          Ipv4Address failedHop);
    void RecvLocalRrep(Ptr<Packet> p, Ipv4Address sender);
    void LocalRepairTimeout(Ipv4Address dst, Ptr<Packet> payload,
                            Ipv4Address failedHop);
    void SendRerr(Ipv4Address dst, Ptr<Packet> piggybackPayload);
    void RecvRerr(Ptr<Packet> p, Ipv4Address sender);

    // ===== Hard Flush =====
    void ScheduleHardFlush();
    void DoHardFlush();

    // ===== Getters (cho test) =====
    NodeRole GetRole() const { return m_clusterState.role; }
    const std::set<Ipv4Address>& GetGoList() const;
    size_t GetVtxSize() const;
    bool IsForwardEligible() const;

private:
    Ptr<Ipv4>             m_ipv4;
    Ptr<Socket>           m_socket;
    Ptr<MetricsCollector> m_metrics;

    // Cấu hình (được set qua NS3 attribute system)
    double   m_pGO;
    Time     m_tSetup;
    Time     m_tCycle;
    uint32_t m_kMax;             // Ngưỡng K_retry (mặc định: 3)
    uint32_t m_rreqCacheSize;    // RREQ Cache LRU size (mặc định: 64)
    Time     m_microTimeout;     // Local repair timeout (mặc định: 5ms)
    double   m_cwMin;            // 10ms
    double   m_alpha;            // 5ms/neighbor

    // State
    ClusterState       m_clusterState;
    DpcrRoutingTable   m_routingTable;
    DpcrPendingQueue   m_pendingQueue;
    RreqCache          m_rreqCache;

    // Timers
    Timer m_setupTimer;
    Timer m_orphanBackoffTimer;
    Timer m_hardFlushTimer;

    // RREQ ID sequence
    uint32_t m_rreqIdSeq;

    // MAC retry tracking: nextHop -> retry_count
    std::map<Ipv4Address, uint32_t> m_macRetryCount;

    // Helper
    Ipv4Address GetLocalAddress() const;
    uint16_t    GetNodeId() const;
    bool        IsNeighbor(Ipv4Address addr) const;
    void        SendPacket(Ptr<Packet> p, Ipv4Address dst, bool broadcast);
    void        RecvPacket(Ptr<Socket> socket);

    // Cross-layer: hook vào WifiMac TxErrCallback
    void RegisterMacCallback(Ptr<NetDevice> dev);
    void OnMacTxFailed(Ptr<const WifiMpdu> mpdu);
};

} // namespace dpcr
} // namespace ns3
```

---

### 2.3 Struct `ClusterState` — dpcr-routing-protocol.h

```cpp
enum class NodeRole { GO, GM, ORPHAN };

struct ClusterState {
    NodeRole              role;
    std::set<Ipv4Address> goList;      // GO_List(v): danh sách GO nghe thấy
    std::set<Ipv4Address> gmMembers;   // GM(v): thành viên (chỉ dùng nếu role==GO)
    std::set<Ipv4Address> nmSet;       // NM(v): GM biên giới
    std::set<Ipv4Address> neighbors;   // N(v): tất cả láng giềng đang nghe thấy
    bool                  isSilent;    // NM(v)==∅ và role==GM → không chuyển tiếp RREQ

    void Reset() {
        goList.clear(); gmMembers.clear(); nmSet.clear();
        role = NodeRole::GM; isSilent = false;
    }
};
```

---

### 2.4 Class `DpcrHelper` — dpcr-routing-protocol.h

Tương tự `AodvHelper`, cung cấp API cho `InternetStackHelper`:

```cpp
class DpcrHelper : public Ipv4RoutingHelper
{
public:
    DpcrHelper();
    DpcrHelper* Copy() const override;
    Ptr<Ipv4RoutingProtocol> Create(Ptr<Node> node) const override;
    void Set(std::string name, const AttributeValue& value);
    int64_t AssignStreams(NodeContainer c, int64_t stream);

private:
    ObjectFactory m_agentFactory;
};
```

---

### 2.5 Class `DpcrHeader` — dpcr-packet.h/.cc

Header 5 bytes cho tất cả loại gói DPCR.

```cpp
enum class MessageType : uint8_t {
    SETUP_GO    = 0x01,
    SETUP_GM    = 0x02,
    RREQ        = 0x03,
    RREP        = 0x04,
    RERR        = 0x05,
    LOCAL_RREQ  = 0x06,
    LOCAL_RREP  = 0x07,
};

class DpcrHeader : public Header
{
public:
    DpcrHeader() = default;
    DpcrHeader(MessageType type, uint16_t senderId, uint16_t targetId);

    static TypeId GetTypeId();
    TypeId GetInstanceTypeId() const override;

    // ns3::Header interface
    uint32_t GetSerializedSize() const override;   // = 5
    void     Serialize(Buffer::Iterator start) const override;
    uint32_t Deserialize(Buffer::Iterator start) override;
    void     Print(std::ostream& os) const override;

    // Accessors
    MessageType GetType()     const { return m_type; }
    uint16_t    GetSenderId() const { return m_senderId; }
    uint16_t    GetTargetId() const { return m_targetId; }
    bool        IsValid()     const;  // Kiểm tra m_type thuộc tập hợp hợp lệ

    void SetType(MessageType t)     { m_type = t; }
    void SetSenderId(uint16_t id)   { m_senderId = id; }
    void SetTargetId(uint16_t id)   { m_targetId = id; }

    bool operator==(const DpcrHeader& o) const;

private:
    MessageType m_type{MessageType::RREQ};
    uint16_t    m_senderId{0};
    uint16_t    m_targetId{0};
};
```

**Layout tuần tự hóa (Big-Endian):**
```
Byte 0     : Frame_Type  (1 byte, uint8_t)
Bytes 1–2  : Sender_ID   (2 bytes, uint16_t, big-endian)
Bytes 3–4  : Target_ID   (2 bytes, uint16_t, big-endian)
```

Ngoài `DpcrHeader`, các loại gói cần thêm payload riêng sẽ dùng header phụ ghép vào packet:

```cpp
// Header mở rộng cho RREQ (thêm sau DpcrHeader)
struct RreqExtHeader : public Header {
    uint32_t rreqId;      // RREQ sequence ID
    uint8_t  hopCount;    // Hop count hiện tại
    // ... Serialize/Deserialize
};

// Header mở rộng cho RREP
struct RrepExtHeader : public Header {
    uint8_t hopCount;
    // ...
};
```

---

### 2.6 Class `DpcrRoutingTable` — dpcr-routing-table.h/.cc

```cpp
class DpcrRoutingTable
{
public:
    // Thêm hoặc cập nhật entry
    bool AddEntry(const RoutingTableEntry& entry);
    // Tìm kiếm theo địa chỉ đích
    bool LookupRoute(Ipv4Address dst, RoutingTableEntry& entry) const;
    // Xóa entry theo địa chỉ đích
    bool DeleteEntry(Ipv4Address dst);
    // Xóa tất cả entry đi qua nextHop (khi liên kết đứt)
    void DeleteEntriesVia(Ipv4Address nextHop);
    // Hard Flush: xóa toàn bộ
    size_t Flush();
    // Kích thước hiện tại
    size_t Size() const;
    // In ra stream (phục vụ PrintRoutingTable)
    void Print(Ptr<OutputStreamWrapper> stream) const;

private:
    std::map<Ipv4Address, RoutingTableEntry> m_table;
};
```

---

### 2.7 Class `DpcrPendingQueue` — dpcr-pending-queue.h/.cc

```cpp
class DpcrPendingQueue
{
public:
    explicit DpcrPendingQueue(size_t maxSize = 10);

    // Enqueue: nếu cùng Dest_ID thì overwrite; nếu đầy thì evict cũ nhất
    void Enqueue(const PendingQueueEntry& entry);
    // Lấy và xóa entry theo Dest_ID
    bool Dequeue(Ipv4Address destId, PendingQueueEntry& out);
    // Kiểm tra tồn tại
    bool Contains(Ipv4Address destId) const;
    // Kích thước
    size_t Size() const;
    // Đánh dấu tất cả entry là "chờ chu kỳ mới" (không xóa ngay khi Hard Flush)
    void MarkWaitingNewCycle();

private:
    size_t m_maxSize;
    // Dùng std::list để duy trì thứ tự insertion (LRU eviction theo Timestamp)
    std::list<PendingQueueEntry> m_queue;
    // Index nhanh theo Dest_ID
    std::unordered_map<uint32_t, std::list<PendingQueueEntry>::iterator> m_index;
};
```

---

### 2.8 Class `RreqCache` — dpcr-routing-protocol.h

LRU Cache lưu các RREQ đã xử lý:

```cpp
struct RreqCacheKey {
    Ipv4Address sourceId;
    uint32_t    rreqId;
    bool operator<(const RreqCacheKey& o) const;
};

struct RreqCacheEntry {
    uint8_t     hopCount;    // Hop count tốt nhất đã thấy
    Ipv4Address prevHop;     // Nút trước tốt nhất (reverse path)
    Time        timestamp;   // Thời điểm nhận lần cuối
};

class RreqCache
{
public:
    explicit RreqCache(size_t maxSize = 64);
    // Trả về true nếu đây là RREQ mới (chưa từng thấy)
    bool IsNew(const RreqCacheKey& key) const;
    // Thêm hoặc cập nhật entry; trả về true nếu cần chuyển tiếp (hopCount cải thiện)
    bool UpdateEntry(const RreqCacheKey& key, uint8_t hopCount, Ipv4Address prevHop);
    // Lấy hop count tốt nhất đã biết
    bool Lookup(const RreqCacheKey& key, RreqCacheEntry& out) const;
    void Clear();

private:
    size_t m_maxSize;
    std::map<RreqCacheKey, RreqCacheEntry>      m_cache;
    std::list<RreqCacheKey>                     m_lruList;
    std::map<RreqCacheKey,
             std::list<RreqCacheKey>::iterator> m_lruIndex;

    void EvictLru();
    void TouchKey(const RreqCacheKey& key);
};
```

---

### 2.9 Class `MetricsCollector` — metrics-collector.h/.cc

Thu thập và xuất các chỉ số hiệu năng cho giao thức DPCR. Không cần phân biệt theo protocol key — chỉ có một tập metrics duy nhất cho DPCR.

```cpp
class MetricsCollector : public Object
{
public:
    static TypeId GetTypeId();

    // Ghi nhận sự kiện
    void OnRreqSent();
    void OnControlBytesSent(uint32_t bytes);
    void OnDataSent();
    void OnDataReceived(Time sendTime);
    void OnLocalRepairSuccess();
    void OnLocalRepairFailed();
    void OnHardFlush(size_t entriesDeleted);

    // Truy vấn (dùng cho Report và test)
    uint64_t GetRreqCount()            const;
    uint64_t GetControlBytes()         const;
    double   GetPdr()                  const;  // (received/sent) * 100%
    double   GetAvgE2eDelayMs()        const;
    uint32_t GetLocalRepairSuccess()   const;
    uint32_t GetLocalRepairFailed()    const;
    uint32_t GetHardFlushCount()       const;
    uint64_t GetHardFlushEntriesTotal() const;

    // Xuất kết quả
    void ExportCsv(const std::string& filename) const;
    void PrintSummary(std::ostream& os) const;

private:
    struct DpcrMetrics {
        uint64_t rreqCount{0};
        uint64_t controlBytes{0};
        uint64_t dataSent{0};
        uint64_t dataReceived{0};
        double   totalE2eDelayMs{0.0};
        uint32_t localRepairSuccess{0};
        uint32_t localRepairFailed{0};
        uint32_t hardFlushCount{0};
        uint64_t hardFlushEntriesTotal{0};
    };

    DpcrMetrics m_metrics;
};
```

**Format file `dpcr-metrics.csv`:**
```
metric_name,value
rreq_count,<value>
control_bytes,<value>
data_sent,<value>
data_received,<value>
pdr_percent,<value>
avg_e2e_delay_ms,<value>
local_repair_success,<value>
local_repair_failed,<value>
hard_flush_count,<value>
hard_flush_entries_total,<value>
```

---

## Mô hình Dữ liệu

### 3.1 RoutingTableEntry

```cpp
struct RoutingTableEntry {
    Ipv4Address destId;      // Địa chỉ IP đích
    Ipv4Address nextHopId;   // Địa chỉ IP next hop
    uint8_t     hopCount;    // Số hop tới đích
    // KHÔNG có trường TTL riêng lẻ (Yêu cầu 5.4, 9.1)
    // Dọn dẹp entry duy nhất thông qua Hard Flush

    bool operator==(const RoutingTableEntry& o) const {
        return destId == o.destId && nextHopId == o.nextHopId
               && hopCount == o.hopCount;
    }
};
```

### 3.2 PendingQueueEntry

```cpp
struct PendingQueueEntry {
    Ipv4Address   destId;                   // Key dùng cho ID-based Overwrite
    Ptr<Packet>   payload;                  // Dữ liệu đang chờ tuyến
    Time          timestamp;                // Thời điểm enqueue (dùng cho LRU eviction)
    bool          waitingNewCycle{false};   // Được đánh dấu khi Hard Flush
};
```

### 3.3 RreqCacheEntry

(đã mô tả trong struct `RreqCacheEntry` ở mục 2.8)

### 3.4 ClusterState

(đã mô tả ở mục 2.3)

### 3.5 Sơ đồ trạng thái Node

```mermaid
stateDiagram-v2
    [*] --> GM_Init : Khởi tạo (rand() > P_GO)
    [*] --> GO_Init : Khởi tạo (rand() <= P_GO)

    GO_Init --> GO_Active : Phát SETUP_GO, nhận SETUP_GM
    GM_Init --> GM_Connected : Nhận SETUP_GO, GO_List ≠ ∅
    GM_Init --> Orphan : T_setup hết, GO_List = ∅

    Orphan --> GO_Active : Backoff timer hết → phát SETUP_GO
    GM_Connected --> GM_Silent : NM(v) = ∅
    GM_Connected --> GM_Gateway : NM(v) ≠ ∅

    GO_Active --> GO_Init : Hard Flush (t = k × T_cycle)
    GM_Connected --> GM_Init : Hard Flush
    GM_Silent --> GM_Init : Hard Flush
    GM_Gateway --> GM_Init : Hard Flush
```

---

## Luồng xử lý chi tiết

### 4.1 Phase Thiết lập Phân cụm (Cluster Setup)

```mermaid
sequenceDiagram
    participant SIM as Simulator
    participant DP as DpcrProtocol
    participant NET as Network (broadcast)

    SIM->>DP: DoInitialize() → StartClusterSetup()
    Note over DP: Lấy mẫu rand() với RNG riêng
    alt rand() <= P_GO
        DP->>DP: SetRole(GO)
        DP->>NET: Broadcast SETUP_GO (trong T_setup)
    else rand() > P_GO
        DP->>DP: SetRole(GM)
    end

    NET-->>DP: RecvSetupGo(sender)
    DP->>DP: GO_List.insert(sender)
    DP->>NET: Unicast SETUP_GM → sender

    NET-->>DP: RecvSetupGm(sender)  [chỉ GO nhận]
    DP->>DP: GM_Members.insert(sender)

    SIM->>DP: T_setup hết → ComputeNM()
    DP->>DP: NM(v) = {u ∈ GM_neighbors | GO_List(u) \ GO_List(v) ≠ ∅}
    DP->>DP: isSilent = (role==GM && NM(v).empty())

    DP->>DP: HandleOrphan()
    alt GO_List.empty() && role==GM
        DP->>DP: role = ORPHAN
        DP->>DP: T_backoff ~ U(0, CW_min + α×|N(v)|)
        Note over DP: OrphanBackoffTimer bắt đầu
    end
```

### 4.2 Phase Khám phá Tuyến (Route Discovery)

```mermaid
sequenceDiagram
    participant APP as Application
    participant DP_SRC as DpcrProtocol (Source)
    participant DP_MID as DpcrProtocol (Intermediate)
    participant DP_DST as DpcrProtocol (Destination)

    APP->>DP_SRC: RouteOutput(dst) → no route
    DP_SRC->>DP_SRC: PendingQueue.Enqueue(dst, packet)
    DP_SRC->>DP_SRC: Tạo RREQ(src, dst, ++rreqId, hop=0)
    DP_SRC-->>DP_MID: Broadcast RREQ

    Note over DP_MID: Kiểm tra IsForwardEligible()
    alt node thuộc V_tx (GO hoặc GM với NM≠∅)
        DP_MID->>DP_MID: RreqCache.IsNew([src, rreqId])?
        alt Chưa từng thấy
            DP_MID->>DP_MID: Lưu reverse path, hop++
            DP_MID->>DP_MID: RreqCache.UpdateEntry(...)
            DP_MID-->>DP_DST: Broadcast RREQ (hop+1)
        else Đã thấy, hop mới < hop cũ (Shorter Path Overwrite)
            DP_MID->>DP_MID: Cập nhật reverse path
            DP_MID-->>DP_DST: Broadcast RREQ (hop mới)
        else Đã thấy, hop mới >= hop cũ
            DP_MID->>DP_MID: Drop RREQ (chống bão)
        end
    else node GM câm lặng
        DP_MID->>DP_MID: Drop RREQ
    end

    DP_DST->>DP_DST: Nhận RREQ → là đích
    DP_DST-->>DP_MID: Unicast RREP(dst, src, hopCount)
    DP_MID-->>DP_SRC: Forward RREP

    DP_SRC->>DP_SRC: RoutingTable.AddEntry(dst, nextHop, hop)
    DP_SRC->>APP: Gửi các packet trong PendingQueue[dst]
```

### 4.3 Phase Bảo trì Tuyến — Local Repair

```mermaid
sequenceDiagram
    participant MAC as WifiMac (Node X)
    participant DP_X as DpcrProtocol (Node X)
    participant DP_Z as DpcrProtocol (Node Z ∈ V_local)
    participant DP_SRC as DpcrProtocol (Source)

    MAC->>DP_X: OnMacTxFailed(mpdu) → K_retry >= K_max
    DP_X->>DP_X: OnMacRetryExceeded(nextHop=Y)
    DP_X->>DP_X: RoutingTable.DeleteEntriesVia(Y)

    Note over DP_X: Bắt đầu Local Repair cho đích D
    alt D ∈ N(X) (láng giềng trực tiếp)
        DP_X-->>APP: Gửi thẳng packet đến D
    else D ∉ N(X)
        DP_X-->>DP_Z: Broadcast LOCAL_RREQ (TTL=1) → V_local
        Note over DP_X: Khởi động micro_timeout timer (5ms)

        alt DP_Z có route tới D
            DP_Z-->>DP_X: Unicast LOCAL_RREP
            DP_X->>DP_X: RoutingTable.AddEntry(D, Z, ...)
            DP_X-->>APP: Tiếp tục gửi packet (qua Z)
        else Không có LOCAL_RREP trong micro_timeout
            DP_X->>DP_X: Tạo RERR với piggyback payload
            DP_X-->>DP_SRC: Unicast RERR theo reverse path
            DP_SRC->>DP_SRC: PendingQueue.Enqueue(D, payload)
        end
    end
```

### 4.4 Phase Hard Flush

```mermaid
sequenceDiagram
    participant SIM as Simulator
    participant DP as DpcrProtocol (mỗi node)

    SIM->>DP: DoHardFlush() tại t = k × T_cycle
    DP->>DP: size = RoutingTable.Flush()
    DP->>DP: m_clusterState.Reset()  [xóa GO_List, NM, GM]
    DP->>DP: PendingQueue.MarkWaitingNewCycle()
    DP->>DP: Metrics.OnHardFlush(size)
    DP->>DP: StartClusterSetup()  [bắt đầu chu kỳ mới]
    DP->>DP: ScheduleHardFlush()  [lên lịch lần tiếp theo]
```

---

## Correctness Properties

*A property is a characteristic or behavior that should hold true across all valid executions of a system — essentially, a formal statement about what the system should do. Properties serve as the bridge between human-readable specifications and machine-verifiable correctness guarantees.*

### Property 1: Round-trip tuần tự hóa DpcrHeader

*Với mọi* bộ giá trị hợp lệ `(Frame_Type, Sender_ID, Target_ID)`, tuần tự hóa header thành byte buffer rồi giải tuần tự hóa trở lại phải tạo ra đối tượng bằng nhau về giá trị tất cả trường.

**Validates: Requirements 13.3**

---

### Property 2: Kích thước tuần tự hóa DpcrHeader luôn là 5 bytes

*Với mọi* `DpcrHeader` hợp lệ, `GetSerializedSize()` phải trả về đúng `5`.

**Validates: Requirements 13.2, 9.2**

---

### Property 3: V_tx luôn là tập con thực sự của V

*Với mọi* kịch bản mô phỏng có ít nhất một GM câm lặng (NM(v) = ∅), số node thực sự chuyển tiếp RREQ phải nhỏ hơn tổng số node $|V|$.

**Validates: Requirements 6.2, 14.2**

---

### Property 4: ID-based Overwrite trên PendingQueue

*Với mọi* `PendingQueue` và hai entry liên tiếp có cùng `Dest_ID`, sau khi thêm entry thứ hai, queue chỉ chứa đúng một entry cho `Dest_ID` đó, và đó phải là entry thứ hai (mới nhất).

**Validates: Requirements 8.7, 9.4**

---

### Property 5: Hard Flush xóa sạch RoutingTable

*Với mọi* trạng thái `RoutingTable` (kể cả khi không có entry nào), sau khi thực thi `Flush()`, kích thước của bảng phải bằng `0`.

**Validates: Requirements 5.1, 5.4, 14.5**

---

### Property 6: RREQ Drop khi hop count không cải thiện

*Với mọi* RREQ đã từng thấy với cặp `[Source_ID, RREQ_ID]` đã có trong cache, nếu `hop_count_new >= hop_count_cached`, node trong $V_{tx}$ phải drop gói và không phát tiếp.

**Validates: Requirements 6.5**

---

### Property 7: Shorter Path Overwrite cập nhật đúng next hop

*Với mọi* RREQ đã từng thấy mà `hop_count_new < hop_count_cached`, node trong $V_{tx}$ phải cập nhật `hop_count_cached = hop_count_new` và ghi đè `next_hop` với node gửi gói mới.

**Validates: Requirements 6.4**

---

### Property 8: Phân phối GO nằm trong khoảng thống kê hợp lệ

*Với mọi* topology tuyến tính 10 node và 100 lần chạy với seed khác nhau, tỷ lệ node GO sau khởi tạo phải nằm trong khoảng $[0.1, 0.6]$.

**Validates: Requirements 3.1, 14.1**

---

## Xử lý Lỗi

### 6.1 Lỗi cấu hình

| Tình huống | Xử lý |
|---|---|
| `--size` < 2 | In lỗi, thoát với code ≠ 0 |
| `--pGO` ∉ (0, 1) | In lỗi, thoát với code ≠ 0 |
| `--time` ≤ 0 | In lỗi, thoát với code ≠ 0 |
| `--mobility` không hợp lệ | In lỗi, thoát với code ≠ 0 |

### 6.2 Lỗi gói tin

| Tình huống | Xử lý |
|---|---|
| `Frame_Type` không hợp lệ | Drop gói + `NS_LOG_WARN("DpcrProtocol: invalid frame type")` |
| Gói quá ngắn (< 5 bytes) | Drop gói + log warning |
| RREP với Source không trong RreqCache | Drop RREP + log warning |

### 6.3 Lỗi tuyến

| Tình huống | Xử lý |
|---|---|
| RouteOutput không tìm được tuyến | Enqueue vào PendingQueue + kích hoạt RREQ |
| Local Repair timeout | Piggyback vào RERR + gửi về source |
| Source nhận RERR | Enqueue vào PendingQueue, chờ chu kỳ `T_cycle` kế tiếp |
| PendingQueue đầy, Dest_ID mới | Evict entry cũ nhất theo Timestamp |

### 6.4 Xử lý node mồ côi

| Tình huống | Xử lý |
|---|---|
| Orphan handler chạy > 1 lần trong T_cycle | Bỏ qua lần thứ hai (Yêu cầu 4.6) |
| Backoff timer xung đột (nhiều Orphan cùng phát) | CW_max phụ thuộc |N(v)| để giảm xung đột |

### 6.5 Cross-layer

| Tình huống | Xử lý |
|---|---|
| MAC callback không register được | `NS_LOG_ERROR` + tiếp tục với routing timeout thay thế |
| WifiMpdu không phải gói DPCR | Bỏ qua |

---

## Chiến lược Kiểm thử

### 7.1 Phương pháp Dual Testing

Chiến lược kiểm thử kết hợp hai cấp độ:
- **Unit tests** (ví dụ cụ thể + edge case): xác minh hành vi chính xác cho các đầu vào cụ thể
- **Property-based tests** (phổ quát): xác minh thuộc tính bất biến trên toàn bộ không gian đầu vào

### 7.2 Property-based Tests

Thư viện: [rapidcheck](https://github.com/emil-e/rapidcheck) — thư viện property-based testing cho C++ được bảo trì tích cực, tích hợp với GTest.

Mỗi property test chạy tối thiểu **100 lần** với đầu vào sinh ngẫu nhiên.

**Tag format**: `// Feature: dpcr-ns3-simulation, Property N: <property_text>`

| Property | Mô tả | File test |
|---|---|---|
| P1 | Round-trip DpcrHeader Serialize/Deserialize | `dpcr-test-header.cc` |
| P2 | GetSerializedSize() == 5 | `dpcr-test-header.cc` |
| P3 | \|V_tx\| < \|V\| khi có GM câm lặng | `dpcr-test-vtx.cc` |
| P4 | PendingQueue ID-based Overwrite | `dpcr-test-queue.cc` |
| P5 | Hard Flush xóa sạch RoutingTable | `dpcr-test-flush.cc` |
| P6 | RREQ Drop khi hop không cải thiện | `dpcr-test-rreq.cc` |
| P7 | Shorter Path Overwrite | `dpcr-test-rreq.cc` |
| P8 | Phân phối GO% trong [0.1, 0.6] | `dpcr-test-cluster.cc` |

**Ví dụ property test P1 với rapidcheck:**

```cpp
// Feature: dpcr-ns3-simulation, Property 1: DpcrHeader serialization round-trip
TEST(DpcrHeaderTest, SerializeDeserializeRoundTrip) {
    rc::check("DpcrHeader round-trip", []() {
        auto typeVal = *rc::gen::elementOf(std::vector<uint8_t>{
            0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07});
        auto senderId = *rc::gen::arbitrary<uint16_t>();
        auto targetId = *rc::gen::arbitrary<uint16_t>();

        ns3::dpcr::DpcrHeader original(
            static_cast<ns3::dpcr::MessageType>(typeVal), senderId, targetId);

        // Serialize vào buffer
        ns3::Buffer buf;
        buf.AddAtStart(original.GetSerializedSize());
        ns3::Buffer::Iterator it = buf.Begin();
        original.Serialize(it);

        // Deserialize ngược lại
        ns3::dpcr::DpcrHeader recovered;
        it = buf.Begin();
        recovered.Deserialize(it);

        RC_ASSERT(original == recovered);
    });
}
```

### 7.3 Unit Tests (Example-based)

| Test | Mô tả | Yêu cầu |
|---|---|---|
| Orphan backoff chỉ chạy 1 lần/cycle | Gọi HandleOrphan() 3 lần trong cùng T_cycle → chỉ 1 lần được xử lý | 4.6 |
| DROP gói Frame_Type không hợp lệ | Parse header với byte 0 = 0xFF → protocol drop + log | 13.4 |
| PendingQueue eviction theo Timestamp | Enqueue 11 entry với Dest_ID khác nhau → entry cũ nhất bị xóa | 9.5 |
| Local Repair Direct Delivery | Đích D là láng giềng → gửi thẳng, không phát LOCAL_RREQ | 8.1 |
| RERR Piggybacking | Local Repair timeout → RERR mang payload data gốc | 8.5 |
| Hard Flush khởi động lại cluster setup | Sau Flush() → ClusterState.reset() + StartClusterSetup() được gọi | 5.2 |
| MetricsCollector PDR đúng công thức | 3 gửi, 2 nhận → PDR = 66.7% | 10.3 |

### 7.4 Integration Tests

| Test | Mô tả | Yêu cầu |
|---|---|---|
| Topology tuyến tính 10 node, ping end-to-end | Gói đến đích trong 100s | 1.4, 6.7 |
| Node di chuyển tại t=T/3 → Local Repair kích hoạt | Tuyến được phục hồi hoặc RERR gửi về source | 12.3 |
| CSV export cuối mô phỏng | File `dpcr-metrics.csv` tồn tại và có đủ các chỉ số | 10.7 |
| PCAP trace khi --pcap bật | File `dpcr-*.pcap` được tạo | 2.5 |

### 7.5 Smoke Tests

| Test | Mô tả | Yêu cầu |
|---|---|---|
| Chương trình khởi động thành công | `./dpcr --size=5 --time=10` thoát với code 0 | 1.4 |
| RandomWaypoint mobility | `--mobility=waypoint` không crash trong 30s | 2.7 |
