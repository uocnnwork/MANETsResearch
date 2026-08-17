# Kế hoạch Triển khai: DPCR NS3 Simulation

## Tổng quan

Triển khai giao thức định tuyến DPCR (Distributed Probabilistic Clustering Routing Protocol) dưới dạng `ns3::Ipv4RoutingProtocol` tùy chỉnh trong NS3 3.41, theo kiến trúc class-based đã mô tả trong design.md. Thứ tự triển khai đi từ các cấu trúc dữ liệu độc lập, lên đến lớp giao thức, rồi wiring vào entry point và cuối cùng là test suite.

## Tasks

- [x] 1. Thiết lập cấu trúc project và tích hợp build system
  - Tạo thư mục `scratch/DPCR/` với cấu trúc con `test/`
  - Viết `scratch/DPCR/CMakeLists.txt`: đăng ký target `dpcr` với tất cả source files (dpcr.cc, dpcr-routing-protocol.cc, dpcr-packet.cc, dpcr-routing-table.cc, dpcr-pending-queue.cc, metrics-collector.cc), link với `ns3::internet`, `ns3::wifi`, `ns3::mobility`, `ns3::aodv`
  - Đăng ký các test executable riêng biệt trong CMakeLists.txt: `dpcr-test-header`, `dpcr-test-queue`, `dpcr-test-flush`, `dpcr-test-vtx`, `dpcr-test-rreq`, `dpcr-test-cluster`
  - Tạo các file header/source rỗng (stub) để build hệ thống không báo lỗi ngay từ đầu
  - _Yêu cầu: 1.4_

- [x] 2. Triển khai `DpcrHeader` — Packet layer
  - [x] 2.1 Viết `dpcr-packet.h`: định nghĩa `enum class MessageType : uint8_t` với 7 giá trị (SETUP_GO=0x01..LOCAL_RREP=0x07), khai báo class `DpcrHeader : public ns3::Header`, khai báo `RreqExtHeader` và `RrepExtHeader`
    - Tuân theo layout big-endian: Byte 0 = Frame_Type, Bytes 1–2 = Sender_ID, Bytes 3–4 = Target_ID
    - _Yêu cầu: 9.2, 13.1, 13.2_
  - [x] 2.2 Viết `dpcr-packet.cc`: triển khai `GetTypeId()`, `GetSerializedSize()` trả về đúng `5`, `Serialize()` ghi big-endian, `Deserialize()` đọc big-endian, `Print()`, `IsValid()` kiểm tra `m_type` trong tập hợp hợp lệ, `operator==`
    - _Yêu cầu: 13.1, 13.2, 13.3_
  - [ ]* 2.3 Viết property test P1 — Round-trip DpcrHeader (`dpcr-test-header.cc`)
    - **Property 1: Serialize(header) rồi Deserialize phải cho ra đối tượng bằng nhau về tất cả trường**
    - Dùng rapidcheck: sinh ngẫu nhiên `(typeVal ∈ {0x01..0x07}, senderId uint16, targetId uint16)`, assert `original == recovered`
    - Tag: `// Feature: dpcr-ns3-simulation, Property 1`
    - **Validates: Requirements 13.3**
  - [ ]* 2.4 Viết property test P2 — `GetSerializedSize() == 5` (`dpcr-test-header.cc`)
    - **Property 2: Với mọi DpcrHeader hợp lệ, GetSerializedSize() trả về đúng 5**
    - Tag: `// Feature: dpcr-ns3-simulation, Property 2`
    - **Validates: Requirements 13.2, 9.2**

- [x] 3. Triển khai `DpcrRoutingTable`
  - [x] 3.1 Viết `dpcr-routing-table.h`: định nghĩa `struct RoutingTableEntry` với 3 trường `{destId, nextHopId, hopCount}` và `operator==`, khai báo class `DpcrRoutingTable` với các phương thức `AddEntry`, `LookupRoute`, `DeleteEntry`, `DeleteEntriesVia`, `Flush`, `Size`, `Print`
    - Không thêm trường TTL vào RoutingTableEntry
    - _Yêu cầu: 9.1, 5.4_
  - [x] 3.2 Viết `dpcr-routing-table.cc`: triển khai toàn bộ phương thức, dùng `std::map<Ipv4Address, RoutingTableEntry>` làm backing store; `Flush()` xóa toàn bộ và trả về số entry đã xóa; `DeleteEntriesVia(nextHop)` xóa tất cả entry có `nextHopId == nextHop`
    - _Yêu cầu: 5.1, 5.4, 7.3_
  - [ ]* 3.3 Viết property test P5 — Hard Flush xóa sạch RoutingTable (`dpcr-test-flush.cc`)
    - **Property 5: Với mọi trạng thái RoutingTable, sau Flush() thì Size() == 0**
    - Dùng rapidcheck: sinh ngẫu nhiên danh sách entries, thêm vào table, gọi Flush(), assert Size() == 0
    - Tag: `// Feature: dpcr-ns3-simulation, Property 5`
    - **Validates: Requirements 5.1, 5.4, 14.5**

- [x] 4. Triển khai `DpcrPendingQueue`
  - [x] 4.1 Viết `dpcr-pending-queue.h`: định nghĩa `struct PendingQueueEntry` với `{destId, payload, timestamp, waitingNewCycle}`, khai báo class `DpcrPendingQueue` với constructor nhận `maxSize`, khai báo các phương thức `Enqueue`, `Dequeue`, `Contains`, `Size`, `MarkWaitingNewCycle`; dùng `std::list` + `std::unordered_map` làm backing store
    - _Yêu cầu: 9.3, 9.4, 9.5_
  - [x] 4.2 Viết `dpcr-pending-queue.cc`: triển khai `Enqueue` với logic ID-based Overwrite (nếu cùng Dest_ID thì ghi đè, nếu đầy và Dest_ID mới thì evict entry có timestamp cũ nhất); triển khai `Dequeue`, `Contains`, `Size`, `MarkWaitingNewCycle`
    - _Yêu cầu: 8.7, 9.3, 9.4, 9.5_
  - [ ]* 4.3 Viết property test P4 — ID-based Overwrite PendingQueue (`dpcr-test-queue.cc`)
    - **Property 4: Thêm hai entry liên tiếp cùng Dest_ID → queue chỉ chứa đúng một entry, đó là entry thứ hai**
    - Dùng rapidcheck: sinh ngẫu nhiên Dest_ID, tạo hai entry, enqueue cả hai, assert Size()==1 và Dequeue trả về entry thứ hai
    - Tag: `// Feature: dpcr-ns3-simulation, Property 4`
    - **Validates: Requirements 8.7, 9.4, 14.4**

- [x] 5. Triển khai `RreqCache`
  - [x] 5.1 Viết phần `RreqCache` trong `dpcr-routing-protocol.h`: định nghĩa `struct RreqCacheKey` với `operator<`, `struct RreqCacheEntry` với `{hopCount, prevHop, timestamp}`, khai báo class `RreqCache` với constructor nhận `maxSize`, các phương thức `IsNew`, `UpdateEntry`, `Lookup`, `Clear`
    - Backing store: `std::map<RreqCacheKey, RreqCacheEntry>` + `std::list<RreqCacheKey>` cho LRU
    - _Yêu cầu: 6.8_
  - [x] 5.2 Triển khai `RreqCache` methods trong `dpcr-routing-protocol.cc`: `IsNew` kiểm tra key chưa có trong cache; `UpdateEntry` thêm mới hoặc cập nhật nếu hopCount cải thiện, evict LRU khi đầy; `Lookup` tìm kiếm entry; `TouchKey` cập nhật vị trí LRU
    - _Yêu cầu: 6.3, 6.4, 6.5, 6.8_

- [x] 6. Checkpoint — Xác minh data structures

  Đảm bảo tất cả unit tests và property tests của DpcrHeader, DpcrRoutingTable, DpcrPendingQueue và RreqCache đều pass. Hỏi nếu có vấn đề.

- [x] 7. Triển khai `MetricsCollector`
  - [x] 7.1 Viết `metrics-collector.h`: khai báo class `MetricsCollector : public ns3::Object` với `GetTypeId()`, các phương thức event (`OnRreqSent`, `OnControlBytesSent`, `OnDataSent`, `OnDataReceived`, `OnLocalRepairSuccess`, `OnLocalRepairFailed`, `OnHardFlush`), các getter (`GetRreqCount`, `GetControlBytes`, `GetPdr`, `GetAvgE2eDelayMs`, `GetLocalRepairSuccess`, `GetLocalRepairFailed`, `GetHardFlushCount`, `GetHardFlushEntriesTotal`), `ExportCsv`, `PrintSummary`; định nghĩa `struct DpcrMetrics` private
    - _Yêu cầu: 10.1, 10.2, 10.3, 10.4, 10.5, 10.6_
  - [x] 7.2 Viết `metrics-collector.cc`: triển khai toàn bộ; `GetPdr()` tính `(dataReceived / dataSent) * 100.0`; `GetAvgE2eDelayMs()` tính `totalE2eDelayMs / dataReceived`; `ExportCsv` xuất file `dpcr-metrics.csv` với format hai cột `metric_name,value`; `PrintSummary` in bảng ra `ostream`
    - _Yêu cầu: 10.3, 10.7, 10.8_

- [x] 8. Triển khai `DpcrProtocol` — Core skeleton và NS3 interface
  - [x] 8.1 Viết phần còn lại của `dpcr-routing-protocol.h`: khai báo `struct ClusterState` với `{role, goList, gmMembers, nmSet, neighbors, isSilent, Reset()}`, `enum class NodeRole`, khai báo đầy đủ class `DpcrProtocol : public Ipv4RoutingProtocol` với tất cả phương thức public/private như trong design, khai báo class `DpcrHelper : public Ipv4RoutingHelper`
    - Tất cả attribute NS3: `P_GO`, `T_Setup`, `T_Cycle`, `K_Max`, `RreqCacheSize`, `MicroTimeout`, `CwMin`, `Alpha`
    - _Yêu cầu: 1.1, 3.1_
  - [x] 8.2 Triển khai `DpcrProtocol::GetTypeId()` và attribute registration trong `dpcr-routing-protocol.cc`: đăng ký tất cả attribute với giá trị mặc định (P_GO=0.3, T_Cycle=30s, K_Max=3, RreqCacheSize=64, MicroTimeout=5ms, CwMin=10ms, Alpha=5ms/neighbor)
    - _Yêu cầu: 1.2, 3.1_
  - [x] 8.3 Triển khai NS3 interface callbacks: `SetIpv4()`, `NotifyInterfaceUp()`, `NotifyInterfaceDown()`, `NotifyAddAddress()`, `NotifyRemoveAddress()`, `PrintRoutingTable()`; triển khai `DoDispose()` giải phóng socket và timers; triển khai helper internals: `GetLocalAddress()`, `GetNodeId()`, `IsNeighbor()`, `SendPacket()`, `RecvPacket()`
    - _Yêu cầu: 1.4_
  - [x] 8.4 Triển khai `RouteOutput()` và `RouteInput()`: `RouteOutput` tra bảng định tuyến, nếu không có tuyến thì enqueue vào PendingQueue và kích hoạt `SendRreq`; `RouteInput` phân loại gói DPCR control vs data, dispatch tới handler tương ứng dựa trên `DpcrHeader.GetType()`; drop và log warning nếu Frame_Type không hợp lệ
    - _Yêu cầu: 6.1, 13.4_
  - [x] 8.5 Triển khai `DpcrHelper`: `GetTypeId()`, constructor khởi tạo `ObjectFactory`, `Copy()`, `Create(node)` dùng factory tạo DpcrProtocol, `Set(name, value)` forward attribute, `AssignStreams()`
    - _Yêu cầu: 1.4_

- [x] 9. Triển khai Cluster Setup
  - [x] 9.1 Triển khai `DoInitialize()` và `StartClusterSetup()`: reset ClusterState, lấy mẫu RNG riêng biệt cho mỗi node, nếu `rand <= P_GO` set role=GO, ngược lại set role=GM; lên lịch `SendSetupGo()` ngay (nếu GO) và `ComputeNM()` sau `T_setup`
    - _Yêu cầu: 3.1_
  - [x] 9.2 Triển khai `SendSetupGo()`: tạo `DpcrHeader(SETUP_GO, nodeId, 0)`, broadcast trong `T_setup`
    - _Yêu cầu: 3.2_
  - [x] 9.3 Triển khai `RecvSetupGo()` và `RecvSetupGm()`: `RecvSetupGo` thêm sender vào `goList`, gửi SETUP_GM unicast về sender; `RecvSetupGm` (chỉ GO) thêm sender vào `gmMembers`
    - _Yêu cầu: 3.3, 3.4_
  - [x] 9.4 Triển khai `ComputeNM()`: với mỗi GM láng giềng `u`, tính `GO_List(u) \ GO_List(v) != ∅` → thêm vào `nmSet`; set `isSilent = (role==GM && nmSet.empty())`; gọi `HandleOrphan()` ngay sau
    - _Yêu cầu: 3.5, 3.6_
  - [x] 9.5 Triển khai `HandleOrphan()` và `OrphanBackoffExpired()`: `HandleOrphan` kiểm tra `role==GM && goList.empty()`, nếu đúng set role=ORPHAN và khởi động backoff timer `U(0, CW_min + α×|N(v)|)`; `OrphanBackoffExpired` đổi role thành GO, phát SETUP_GO; đảm bảo mỗi node chỉ xử lý Orphan tối đa 1 lần/cycle
    - _Yêu cầu: 4.1, 4.2, 4.3, 4.4, 4.6_
  - [ ]* 9.6 Viết property test P8 — Phân phối GO nằm trong [0.1, 0.6] (`dpcr-test-cluster.cc`)
    - **Property 8: Topology tuyến tính 10 node, 100 seed khác nhau → tỷ lệ GO ∈ [0.1, 0.6]**
    - Tạo 100 DpcrProtocol instances với seed khác nhau, đếm số GO, tính tỷ lệ, assert trong range
    - Tag: `// Feature: dpcr-ns3-simulation, Property 8`
    - **Validates: Requirements 3.1, 14.1**

- [x] 10. Triển khai Route Discovery (RREQ/RREP)
  - [x] 10.1 Triển khai `SendRreq()`: tăng `m_rreqIdSeq`, tạo packet với `DpcrHeader(RREQ)` + `RreqExtHeader{rreqId, hop=0}`, ghi vào MetricsCollector, broadcast
    - _Yêu cầu: 6.1_
  - [x] 10.2 Triển khai `RecvRreq()`: kiểm tra `IsForwardEligible()` (node trong V_tx = GO ∪ {GM | NM≠∅}); drop nếu isSilent; gọi `RreqCache.IsNew(key)` — nếu mới thì lưu reverse path và forward; nếu đã biết với hop tốt hơn (Shorter Path Overwrite) thì cập nhật cache và forward; nếu hop bằng hoặc tệ hơn thì drop
    - _Yêu cầu: 6.2, 6.3, 6.4, 6.5_
  - [x] 10.3 Triển khai `SendRrep()` và `RecvRrep()`: node đích nhận RREQ → tạo `DpcrHeader(RREP)` + `RrepExtHeader{hopCount}`, unicast theo reverse path; node trung gian forward RREP; node nguồn nhận RREP → `RoutingTable.AddEntry()`, dequeue và gửi các packet từ PendingQueue
    - _Yêu cầu: 6.6, 6.7_
  - [ ]* 10.4 Viết property test P3 — V_tx là tập con thực sự của V (`dpcr-test-vtx.cc`)
    - **Property 3: Với mọi kịch bản có ít nhất một GM câm lặng, |V_tx| < |V|**
    - Tạo topology có GM với NM=∅, gọi RecvRreq, đếm số node forward RREQ, assert < tổng số node
    - Tag: `// Feature: dpcr-ns3-simulation, Property 3`
    - **Validates: Requirements 6.2, 14.2**
  - [ ]* 10.5 Viết property test P6 — RREQ Drop khi hop không cải thiện (`dpcr-test-rreq.cc`)
    - **Property 6: Với mọi RREQ đã biết mà hop_new >= hop_cached, node phải drop và không forward**
    - **Validates: Requirements 6.5**
  - [ ]* 10.6 Viết property test P7 — Shorter Path Overwrite cập nhật đúng next hop (`dpcr-test-rreq.cc`)
    - **Property 7: hop_new < hop_cached → cache cập nhật hop_cached=hop_new và next_hop=sender mới**
    - **Validates: Requirements 6.4**

- [x] 11. Checkpoint — Xác minh Route Discovery

  Đảm bảo các test RREQ/RREP và V_tx pass. Hỏi nếu có vấn đề.

- [x] 12. Triển khai Cross-layer MAC Trigger
  - [x] 12.1 Triển khai `RegisterMacCallback()` và `OnMacTxFailed()`: trong `NotifyInterfaceUp()` gọi `RegisterMacCallback(dev)` để hook vào `WifiMac::TxErrCallback`; `OnMacTxFailed` tăng `m_macRetryCount[nextHop]`, nếu đạt K_max thì gọi `OnMacRetryExceeded(nextHop)`
    - _Yêu cầu: 7.1, 7.2_
  - [x] 12.2 Triển khai `OnMacRetryExceeded()`: gọi `RoutingTable.DeleteEntriesVia(failedHop)`, dừng gửi dữ liệu qua hop đó, khởi động `StartLocalRepair` cho từng đích đang pending
    - _Yêu cầu: 7.3, 7.4_

- [x] 13. Triển khai Local Repair
  - [x] 13.1 Triển khai `StartLocalRepair()`: nếu đích D ∈ N(X) thì gửi trực tiếp; ngược lại phát `LOCAL_RREQ(TTL=1)` tới V_local = NM(X) ∪ NO(X), khởi động `micro_timeout` timer
    - _Yêu cầu: 8.1, 8.2_
  - [x] 13.2 Triển khai `RecvLocalRrep()`: nhận LOCAL_RREP từ Z → cập nhật `RoutingTable(D, Z, ...)`, hủy micro_timeout timer, tiếp tục gửi packet
    - _Yêu cầu: 8.3, 8.4_
  - [x] 13.3 Triển khai `LocalRepairTimeout()`, `SendRerr()`, `RecvRerr()`: khi timeout → tạo RERR với piggyback payload, unicast về source theo reverse path; source nhận RERR → enqueue payload vào PendingQueue với ID-based Overwrite
    - _Yêu cầu: 8.5, 8.6, 8.7_

- [x] 14. Triển khai Hard Flush
  - [x] 14.1 Triển khai `ScheduleHardFlush()` và `DoHardFlush()`: `ScheduleHardFlush` lên lịch `DoHardFlush` tại `t = k × T_cycle`; `DoHardFlush` gọi `RoutingTable.Flush()`, `ClusterState.Reset()`, `PendingQueue.MarkWaitingNewCycle()`, `Metrics.OnHardFlush(size)`, rồi `StartClusterSetup()` và `ScheduleHardFlush()` cho lần tiếp theo
    - _Yêu cầu: 5.1, 5.2, 5.3, 5.4_
  - [x] 14.2 Gọi `ScheduleHardFlush()` trong `DoInitialize()` để kích hoạt chu kỳ đầu tiên
    - _Yêu cầu: 5.1_

- [ ] 15. Triển khai `DpcrExample` — Entry point
  - [ ] 15.1 Viết class `DpcrExample` trong `dpcr.cc` với đầy đủ private fields: `m_size=20`, `m_totalTime=100`, `m_pGO=0.3`, `m_tCycle=30`, `m_pcap=false`, `m_printRoutes=false`, `m_mobility="constant"`, các container NS3, `Ptr<MetricsCollector> m_metrics`
    - _Yêu cầu: 1.1_
  - [ ] 15.2 Triển khai `Configure()`: đăng ký tất cả tham số dòng lệnh (`--size`, `--time`, `--pGO`, `--cycle`, `--pcap`, `--printRoutes`, `--mobility`, `--compareAodv`); validate: size≥2, pGO∈(0,1), time>0, mobility∈{"constant","waypoint"} — nếu sai thì in lỗi, trả về false; set seed cố định `12345`
    - _Yêu cầu: 1.2, 1.3, 1.5_
  - [x] 15.3 Triển khai `CreateNodes()` và `SetupMobility()`: tạo `m_size` node, đặt tên `"node-{i}"`; `SetupMobility` phân nhánh theo `m_mobility`: `"constant"` dùng `GridPositionAllocator` + `ConstantPositionMobilityModel`, `"waypoint"` dùng `RandomWaypointMobilityModel` với vùng 500×500 m
    - _Yêu cầu: 2.1, 2.2, 2.7_
  - [x] 15.4 Triển khai `CreateDevices()`: cấu hình `YansWifiPhy`, `AdhocWifiMac`, `YansWifiChannel` mặc định, `ConstantRateWifiManager` với `OfdmRate6Mbps`; bật PCAP nếu `m_pcap`
    - _Yêu cầu: 2.3, 2.4, 2.5_
  - [x] 15.5 Triển khai `InstallInternetStack()`: tạo `DpcrHelper`, set attribute `P_GO` và `T_Cycle`; gọi `InternetStackHelper.SetRoutingHelper()` rồi Install; gán IP `10.0.0.0/8`; nếu `m_printRoutes` dump cluster state và routing table; nếu `--compareAodv` thiết lập thêm AODV network stack song song
    - _Yêu cầu: 1.4, 2.6, 3.1, 5.5, 11.1, 11.2_
  - [x] 15.6 Triển khai `InstallApplications()`: cài `UdpClient/UdpServer` từ node 0 đến node `size-1`, rate=512 bps, packet size=64 bytes; lên lịch di chuyển node `size/2` ra ngoài vùng phủ sóng tại `t = totalTime/3`; ghi log thời điểm mất liên kết vào `dpcr-repair.log`
    - _Yêu cầu: 12.1, 12.2, 12.3, 12.4_
  - [x] 15.7 Triển khai `Run()` và `Report()`: `Run` gọi đúng thứ tự `CreateNodes → CreateDevices → InstallInternetStack → InstallApplications → Simulator::Stop → Simulator::Run → Simulator::Destroy`; `Report` gọi `m_metrics->PrintSummary(cout)` và `m_metrics->ExportCsv("dpcr-metrics.csv")`
    - _Yêu cầu: 1.4, 10.7, 10.8_

- [x] 16. Checkpoint — Smoke test và Integration

  Chạy `./dpcr --size=5 --time=10` để xác minh chương trình thoát với code 0. Chạy `./dpcr --size=10 --time=100 --pcap=true --printRoutes=true` để kiểm tra file output. Hỏi nếu có vấn đề.

- [ ] 17. Viết Integration tests và Unit tests bổ sung
  - [ ]* 17.1 Viết integration test: topology tuyến tính 10 node, ping end-to-end trong 100s (`dpcr-test-vtx.cc` hoặc file mới)
    - Xác minh PDR > 0, gói đến đích
    - _Yêu cầu: 1.4, 6.7_
  - [ ]* 17.2 Viết integration test: node di chuyển tại t=T/3 → Local Repair kích hoạt (`dpcr-test-vtx.cc`)
    - Xác minh tuyến được phục hồi hoặc RERR gửi về source
    - _Yêu cầu: 12.3_
  - [ ]* 17.3 Viết unit test: Orphan backoff chỉ xử lý 1 lần/cycle
    - Gọi `HandleOrphan()` 3 lần trong cùng T_cycle → chỉ 1 lần được thực thi
    - _Yêu cầu: 4.6_
  - [ ]* 17.4 Viết unit test: DROP gói Frame_Type không hợp lệ
    - Parse header với byte 0 = 0xFF → protocol drop + NS_LOG_WARN
    - _Yêu cầu: 13.4_
  - [ ]* 17.5 Viết unit test: PendingQueue eviction theo Timestamp
    - Enqueue 11 entry với Dest_ID khác nhau vào queue maxSize=10 → entry cũ nhất bị xóa
    - _Yêu cầu: 9.5_
  - [ ]* 17.6 Viết unit test: Local Repair Direct Delivery
    - Đích D là láng giềng trực tiếp → gửi thẳng, không phát LOCAL_RREQ
    - _Yêu cầu: 8.1_
  - [ ]* 17.7 Viết unit test: MetricsCollector PDR đúng công thức
    - 3 gói gửi, 2 gói nhận → PDR = 66.7%
    - _Yêu cầu: 10.3_
  - [ ]* 17.8 Viết unit test: Hard Flush khởi động lại cluster setup
    - Sau `DoHardFlush()` → `ClusterState.Reset()` được gọi và role reset về GM/GO
    - _Yêu cầu: 5.2_

- [x] 18. Checkpoint cuối — Đảm bảo tất cả tests pass

  Chạy toàn bộ test suite. Kiểm tra file output: `dpcr-metrics.csv`, `dpcr.cluster`, `dpcr.routes`, `dpcr.flush`, `dpcr-repair.log`, `dpcr-*.pcap`. Hỏi nếu có vấn đề.

## Notes

- Tasks đánh dấu `*` là tùy chọn và có thể bỏ qua để triển khai MVP nhanh hơn
- Mỗi task tham chiếu yêu cầu cụ thể để truy xuất nguồn gốc
- Property tests dùng thư viện [rapidcheck](https://github.com/emil-e/rapidcheck) — cần cài và link trong CMakeLists.txt
- Tất cả code trong namespace `ns3::dpcr`, ngôn ngữ C++17
- Checkpoint giúp phát hiện lỗi sớm sau mỗi nhóm tính năng
- Các property test validate bất biến phổ quát; unit test validate ví dụ cụ thể và edge case

## Task Dependency Graph

```json
{
  "waves": [
    { "id": 0, "tasks": ["2.1", "3.1", "4.1", "5.1"] },
    { "id": 1, "tasks": ["2.2", "3.2", "4.2", "5.2"] },
    { "id": 2, "tasks": ["2.3", "2.4", "3.3", "4.3", "7.1"] },
    { "id": 3, "tasks": ["7.2", "8.1"] },
    { "id": 4, "tasks": ["8.2", "8.3"] },
    { "id": 5, "tasks": ["8.4", "8.5"] },
    { "id": 6, "tasks": ["9.1", "9.2"] },
    { "id": 7, "tasks": ["9.3", "9.4"] },
    { "id": 8, "tasks": ["9.5", "9.6"] },
    { "id": 9, "tasks": ["10.1", "10.2"] },
    { "id": 10, "tasks": ["10.3", "10.4", "10.5", "10.6"] },
    { "id": 11, "tasks": ["12.1"] },
    { "id": 12, "tasks": ["12.2"] },
    { "id": 13, "tasks": ["13.1"] },
    { "id": 14, "tasks": ["13.2", "13.3"] },
    { "id": 15, "tasks": ["14.1"] },
    { "id": 16, "tasks": ["14.2"] },
    { "id": 17, "tasks": ["15.1", "15.2"] },
    { "id": 18, "tasks": ["15.3", "15.4"] },
    { "id": 19, "tasks": ["15.5"] },
    { "id": 20, "tasks": ["15.6"] },
    { "id": 21, "tasks": ["15.7"] },
    { "id": 22, "tasks": ["17.1", "17.2", "17.3", "17.4", "17.5", "17.6", "17.7", "17.8"] }
  ]
}
```
