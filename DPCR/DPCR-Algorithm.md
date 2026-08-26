# DPCR — Distributed Probabilistic Clustering Routing

> Tài liệu mô tả chi tiết thuật toán, cấu trúc dữ liệu, mô hình toán học và cơ chế hoạt động của giao thức định tuyến DPCR trong mạng ad hoc.

---

## Mục lục

1. [Tổng quan](#1-tổng-quan)
2. [Kiến trúc tổng thể](#2-kiến-trúc-tổng-thể)
3. [Mô hình phân cụm](#3-mô-hình-phân-cụm)
4. [Cấu trúc gói tin](#4-cấu-trúc-gói-tin)
5. [Giai đoạn thiết lập cụm](#5-giai-đoạn-thiết-lập-cụm)
6. [Khám phá tuyến đường](#6-khám-phá-tuyến-đường)
7. [Duy trì tuyến đường](#7-duy-trì-tuyến-đường)
8. [Cơ chế Hard Flush](#8-cơ-chế-hard-flush)
9. [Bảng định tuyến](#9-bảng-định-tuyến)
10. [Hàng đợi gói chờ tuyến](#10-hàng-đợi-gói-chờ-tuyến)
11. [Mô hình toán học](#11-mô-hình-toán-học)
12. [Thu thập và đánh giá hiệu năng](#12-thu-thập-và-đánh-giá-hiệu-năng)
13. [Luồng xử lý gói tin từ đầu đến cuối](#13-luồng-xử-lý-gói-tin-từ-đầu-đến-cuối)
14. [Tham số cấu hình](#14-tham-số-cấu-hình)

---

## 1. Tổng quan

**DPCR** (Distributed Probabilistic Clustering Routing) là giao thức định tuyến phản ứng (reactive) dựa trên phân cụm, thiết kế cho mạng tự tổ chức ad hoc — bất kỳ kiểu kết nối nào có thể hình thành topology động (không dây, mesh, v.v.).

### Mục tiêu thiết kế

| Mục tiêu | Cơ chế |
|---|---|
| Giảm chi phí điều khiển so với AODV/flooding thuần | Chỉ các nút có vai trò trong cụm (GO, NM) mới được phép forward RREQ |
| Xử lý di động tốt | Định kỳ tái tổ chức cụm và xóa bảng định tuyến cũ (Hard Flush) |
| Phục hồi cục bộ nhanh khi đứt liên kết | Local Repair với micro-timeout 5 ms, không cần flood toàn mạng |
| Không phụ thuộc vào tín hiệu vật lý hay mô hình năng lượng | Định tuyến theo hop count, bầu chọn cụm theo xác suất |

### Vị trí trong ngăn xếp giao thức

```
┌────────────────────────────┐
│     Ứng dụng (UDP/TCP)     │
├────────────────────────────┤
│      IP Layer (IPv4)       │
├────────────────────────────┤
│   DPCR Routing Protocol    │  ← giao thức này
├────────────────────────────┤
│   MAC / Link Layer         │  ← cross-layer: đọc tín hiệu DroppedMpdu
├────────────────────────────┤
│   Physical / Radio Layer   │
└────────────────────────────┘
```

DPCR cắm vào như một `Ipv4RoutingProtocol` và tương tác ngược xuống MAC layer thông qua callback `DroppedMpdu` và promiscuous receive để phát hiện sự cố liên kết sớm.

---

## 2. Kiến trúc tổng thể

Giao thức được chia thành các thành phần độc lập:

```
┌─────────────────────────────────────────────────────┐
│                  DpcrProtocol                        │
│                                                      │
│  ┌───────────────┐   ┌──────────────────────────┐   │
│  │ Cluster Setup │   │    Route Discovery        │   │
│  │ (SETUP_GO,    │   │  (RREQ / RREP)            │   │
│  │  SETUP_GM)    │   └──────────────────────────┘   │
│  └───────────────┘                                   │
│  ┌───────────────┐   ┌──────────────────────────┐   │
│  │  Hard Flush   │   │   Route Maintenance       │   │
│  │  (periodic)   │   │ (LOCAL_RREQ / LOCAL_RREP  │   │
│  └───────────────┘   │  / RERR + MAC cross-layer)│   │
│                      └──────────────────────────┘   │
│  ┌──────────────┐   ┌─────────────────┐             │
│  │RoutingTable  │   │  PendingQueue   │             │
│  │(hop-count    │   │  (per-dst buf)  │             │
│  │ best-path)   │   └─────────────────┘             │
│  └──────────────┘                                   │
│  ┌──────────────┐   ┌─────────────────┐             │
│  │  RreqCache   │   │ MetricsCollector│             │
│  │  (LRU dedup) │   │ (PDR, delay...) │             │
│  └──────────────┘   └─────────────────┘             │
└─────────────────────────────────────────────────────┘
```

---

## 3. Mô hình phân cụm

### 3.1 Vai trò nút

Mỗi nút trong mạng giữ một trong ba vai trò tại mọi thời điểm:

| Vai trò | Tên | Mô tả |
|---|---|---|
| **GO** | Group Owner | Trưởng cụm; thu thập danh sách thành viên (GM), được phép forward mọi RREQ |
| **GM** | Group Member | Thành viên cụm; chỉ forward RREQ nếu là biên giới liên cụm (NM) |
| **ORPHAN** | Mồ côi | Chưa tìm thấy GO nào; không được phép forward RREQ |

### 3.2 Trạng thái cụm

Mỗi nút lưu một `ClusterState` gồm:

| Trường | Ký hiệu | Ý nghĩa |
|---|---|---|
| `role` | — | Vai trò hiện tại: GO / GM / ORPHAN |
| `goList` | $G(v)$ | Tập GO mà nút $v$ đã nghe thấy trong chu kỳ hiện tại |
| `gmMembers` | $M(v)$ | Tập GM trực thuộc $v$ (chỉ có nghĩa khi `role == GO`) |
| `nmSet` | $NM(v)$ | Tập GM biên giới liên cụm của $v$ (chỉ có nghĩa khi `role == GM`) |
| `neighbors` | $N(v)$ | Tập tất cả láng giềng đã nghe thấy |
| `neighborGoList` | $G(u), u \in N(v)$ | Danh sách GO của từng láng giềng (học từ SETUP_GM) |

### 3.3 Định nghĩa NM (Network Member / biên giới liên cụm)

Nút $u$ là NM của $v$ khi và chỉ khi $u$ nhìn thấy ít nhất một GO mà $v$ không biết:

$$u \in NM(v) \iff G(u) \setminus G(v) \neq \emptyset$$

NM là "cầu nối" giữa hai cụm. Trong bước forward RREQ, chỉ GO và NM mới được phép tiếp tục lan truyền — đây là cơ chế cốt lõi để hạn chế flooding.

### 3.4 Double-buffering trạng thái cụm

Mỗi nút duy trì song song hai bản sao trạng thái:

```
m_shadowState  ← đang được tích lũy trong T_setup (170 ms)
m_clusterState ← đang được dùng cho routing ngay lúc này
```

Khi kết thúc chu kỳ thiết lập (`ComputeNM`), shadow hoán đổi vào main một cách nguyên tử. Nhờ vậy routing không bị gián đoạn trong suốt quá trình tái tổ chức cụm.

---

## 4. Cấu trúc gói tin

### 4.1 Tổng quan các loại gói

| Loại | Giá trị | Hướng | Mục đích |
|---|---|---|---|
| `SETUP_GO` | `0x01` | Broadcast | Nút công bố mình là GO |
| `SETUP_GM` | `0x02` | Broadcast | Nút quảng bá danh sách GO của mình |
| `RREQ` | `0x03` | Broadcast (flood có lọc) | Yêu cầu khám phá tuyến |
| `RREP` | `0x04` | Unicast | Trả lời tuyến (ngược chiều về nguồn) |
| `RERR` | `0x05` | Unicast | Thông báo đứt tuyến (kèm payload gốc) |
| `LOCAL_RREQ` | `0x06` | Broadcast TTL=1 | Yêu cầu sửa cục bộ, chỉ 1 hop |
| `LOCAL_RREP` | `0x07` | Unicast | Trả lời sửa cục bộ |

### 4.2 DpcrHeader — header chung (5 byte)

```
 0        7 8      15 16     23 24     31 32     39
 ┌─────────┬─────────┬─────────┬─────────┬─────────┐
 │  Type   │   Sender_ID (16 bit)  │   Target_ID (16 bit)  │
 └─────────┴─────────────────────┴─────────────────────────┘
  [Byte 0]      [Bytes 1–2]              [Bytes 3–4]
```

| Trường | Kích thước | Mô tả |
|---|---|---|
| `Frame_Type` | 1 byte | Loại gói (`MessageType`) |
| `Sender_ID` | 2 byte (big-endian) | 16 bit thấp của địa chỉ IP nút gửi |
| `Target_ID` | 2 byte (big-endian) | 16 bit thấp của địa chỉ IP nút đích |

> Địa chỉ IP đầy đủ được phục hồi từ `Target_ID` tại runtime bằng cách ghép với subnet prefix của giao diện hiện tại → không phụ thuộc lớp mạng cố định.

### 4.3 RreqExtHeader — mở rộng cho RREQ / LOCAL_RREQ (5 byte)

Ghép ngay sau `DpcrHeader`:

```
 0       7 8      15 16     23 24     31 32     39
 ┌─────────┬─────────┬─────────┬─────────┬─────────┐
 │         RREQ_ID (32 bit, big-endian)    │HopCount│
 └─────────┴─────────────────────────────┴─────────┘
           [Bytes 0–3]                     [Byte 4]
```

| Trường | Kích thước | Mô tả |
|---|---|---|
| `rreqId` | 4 byte | Số thứ tự RREQ toàn cục tại nguồn, tăng dần |
| `hopCount` | 1 byte | Số hop hiện tại; tăng mỗi lần forward; tối đa 32 |

### 4.4 RrepExtHeader — mở rộng cho RREP / LOCAL_RREP (1 byte)

```
 0       7
 ┌─────────┐
 │HopCount │
 └─────────┘
```

`hopCount` bắt đầu từ 0 tại nút đích và tăng dần trên đường về nguồn.

### 4.5 Payload SETUP_GM

Sau `DpcrHeader`:

```
[Count: 1 byte] [Addr1: 4 byte] [Addr2: 4 byte] ... [AddrN: 4 byte]
```

Chứa toàn bộ danh sách GO mà nút gửi đã biết, để các nút nhận tính được quan hệ NM.

### 4.6 Payload RERR

Sau `DpcrHeader`:

```
[Protocol: 1 byte] [Raw DATA bytes của gói gốc]
```

Byte `Protocol` (số giao thức IP: TCP=6, UDP=17, ...) giúp nút nguồn tái tạo `Ipv4Header` khi re-enqueue gói sau khi nhận RERR.

---

## 5. Giai đoạn thiết lập cụm

### 5.1 Cấu trúc thời gian một chu kỳ

```
t=0             t=T_phase1=50ms          t=T_phase1+T_phase2=170ms   t=T_cycle
│◄── Phase 1 ──►│◄───── Phase 2 ─────────►│                           │
│               │                          │                           │
│ SETUP_GO/GM   │  Orphan backoff chạy     │ ComputeNM():              │
│ lan truyền    │  (window tối đa 120ms)   │ swap shadow→main          │
│               │                          │ Hard Flush RT             │
│               │                          │                           │
└───────────────┴──────────────────────────┴───────────────────────────┘
                                                                  DoHardFlush() kích hoạt
                                                                  chu kỳ tiếp theo
```

### 5.2 Phase 1: Bầu chọn GO (0 → T_phase1)

**Bầu chọn độc lập:**
Mỗi nút lấy mẫu ngẫu nhiên $r \sim U(0,1)$. Nếu $r \leq P_{GO}$ (mặc định 0.3), nút nhận vai trò GO và ngay lập tức phát broadcast `SETUP_GO`.

**Khi nhận `SETUP_GO`:**
- Thêm người gửi vào `shadow.goList` và `shadow.neighbors`.
- Nếu đang ở trạng thái ORPHAN: hủy backoff, trở về GM.
- Phát broadcast `SETUP_GM` kèm danh sách GO hiện tại của mình.

**Khi nhận `SETUP_GM`:**
- Phân tích danh sách GO trong payload.
- Nếu `role == GO`: thêm người gửi vào `shadow.gmMembers`.
- Nếu `role == GM`: kiểm tra điều kiện NM — nếu $G(\text{sender}) \setminus G(v) \neq \emptyset$ thì thêm người gửi vào `shadow.nmSet`.
- Nếu đang ORPHAN và danh sách GO không rỗng: hủy backoff, trở về GM.

### 5.3 Xử lý nút mồ côi (Orphan)

Khi kết thúc Phase 1 (`EndPhase1`), mỗi nút kiểm tra điều kiện mồ côi thực sự:

$$\text{orphan}(v) \iff G(v) = \emptyset \;\wedge\; \forall u \in N(v): G(u) = \emptyset$$

Điều này có nghĩa: nút $v$ không những chưa nghe thấy GO nào, mà toàn bộ láng giềng cũng vậy — không có GO nào trong vùng lân cận 2 hop.

**Cơ chế backoff tự bầu GO:**
Nếu là orphan, nút tính một thời gian chờ ngẫu nhiên trước khi tự phong GO:

$$\text{delay} \sim U\!\left(0,\; CW_{\min} + \alpha \cdot |N(v)|\right)$$

- $CW_{\min} = 10\text{ ms}$, $\alpha = 5\text{ ms/láng giềng}$
- Cửa sổ backoff tỉ lệ với số láng giềng để giảm xác suất hai nút mồ côi cùng broadcast GO đồng thời
- Nút nào hết backoff trước sẽ phát `SETUP_GO`; các nút còn lại nhận được sẽ hủy backoff, trở về GM

### 5.4 Kết thúc thiết lập: ComputeNM

Tại $t = T_{\text{phase1}} + T_{\text{phase2}}$:

1. **Hoán đổi trạng thái**: `m_clusterState ← m_shadowState` (nguyên tử)
2. **Hard Flush bảng định tuyến** (từ chu kỳ 2 trở đi): xóa toàn bộ các tuyến cũ
3. **Khởi động lại RREQ** cho các gói còn trong hàng đợi chờ tuyến

---

## 6. Khám phá tuyến đường

### 6.1 Phát RREQ từ nguồn

Khi ứng dụng gửi gói nhưng không có tuyến đến đích, nguồn:
1. Lưu gói vào **hàng đợi chờ tuyến** (`PendingQueue`) cùng thời điểm gửi
2. Phát broadcast `RREQ` với `rreqId` mới (tăng dần), `hopCount = 0`
3. Ghi đích vào tập `m_pendingRreq` để tránh phát RREQ trùng lặp

### 6.2 Điều kiện forward RREQ — tập V_tx

Khi nút trung gian nhận RREQ, nó chỉ được phép forward nếu thỏa điều kiện:

| Vai trò nút | Điều kiện forward |
|---|---|
| GO | $(M(v) \setminus \{\text{sender}\}) \cup (G(v) \setminus \{\text{sender}\}) \neq \emptyset$ |
| GM | $(G(v) \setminus \{\text{sender}\}) \cup (NM(v) \setminus \{\text{sender}\}) \neq \emptyset$ |
| ORPHAN | Không bao giờ forward |

Ý nghĩa: GO forward vì có thể tiếp cận GM của mình hoặc GO khác; GM forward vì biết GO hoặc có NM có thể tiếp tục; ORPHAN bị loại khỏi "xương sống" phát tán RREQ. Đây là cơ chế giảm flooding cốt lõi của DPCR.

### 6.3 Dedup RREQ — RreqCache (LRU)

Mỗi nút duy trì một cache LRU kích thước tối đa $C_{\text{rreq}}$ (mặc định 64):
- **Key**: `(sourceId, rreqId)`
- **Giá trị**: `hopCount` tốt nhất đã thấy, `prevHop`, timestamp
- Nếu RREQ có `(sourceId, rreqId)` đã thấy → không forward lại
- Nếu đường đến nguồn qua RREQ này ngắn hơn → cập nhật cache, nhưng vẫn không forward lại (đã flood rồi)

Cache bị xóa sạch tại mỗi Hard Flush để tránh giữ nguyên dấu vết của chu kỳ trước.

### 6.4 Cài đặt tuyến ngược (Reverse Route)

Mọi nút nhận được RREQ đều cài đặt tuyến đến **nguồn** qua `sender` với `hopCount + 1`, bất kể có forward hay không. Điều này xây dựng "vệt breadcrumb" để RREP đi về.

### 6.5 Gửi RREP từ đích

Nút đích nhận RREQ:
1. Cài đặt tuyến đến nguồn qua `sender`
2. Phát unicast `RREP` về phía `sender` với `hopCount = 0`

### 6.6 Forward RREP ngược về nguồn

Mỗi nút trung gian nhận RREP:
1. Tra bảng định tuyến để biết đường về `rrepDst` (nguồn RREQ gốc)
2. Cài đặt tuyến đến `rrepSrc` (đích RREQ gốc) qua `sender`
3. Forward RREP unicast đến next hop về phía nguồn
4. Giới hạn hop: nếu `hopCount >= 32` thì bỏ

### 6.7 Nhận RREP tại nguồn

1. Cài đặt tuyến đến đích
2. Xóa đích khỏi `m_pendingRreq`
3. **Xả hàng đợi chờ tuyến**: gửi tất cả gói đang chờ đến đích đó

---

## 7. Duy trì tuyến đường

### 7.1 Phát hiện đứt liên kết — Cross-layer với MAC

DPCR không dùng Hello message định kỳ. Thay vào đó, nó khai thác tầng MAC:

- **`DroppedMpdu` trace**: mỗi khi MAC báo dropped frame (data/QoS-data) → tăng `retryCount[nextHop]`
- **Promiscuous receive**: mỗi khi nhận được bất kỳ frame nào → ghi lại địa chỉ MAC của sender ngay (`m_lastMacSender`) → dùng để xác định upstream node cho RERR

Khi `retryCount[nextHop] >= K_{\max}` (mặc định 3), liên kết đến `nextHop` bị coi là đứt → kích hoạt `OnMacRetryExceeded`.

### 7.2 Phản ứng khi liên kết đứt

```
OnMacRetryExceeded(nextHop)
  ├─ GetDestinationsVia(nextHop) → snapshot danh sách đích bị ảnh hưởng
  ├─ DeleteEntriesVia(nextHop)   → xóa tất cả tuyến qua nextHop
  └─ Với mỗi đích bị ảnh hưởng:
       └─ StartLocalRepair(dst, pqe, failedHop, prevHop)
```

### 7.3 Local Repair (sửa cục bộ)

Local Repair là cơ chế phục hồi tuyến nhanh, không cần flood toàn mạng:

**Bước 1: Kiểm tra shortcut trực tiếp**
Nếu đích $dst$ đang là láng giềng trực tiếp của nút đang sửa → giao hàng luôn, không cần timer.

**Bước 2: Tính tập V_local**
$$V_{\text{local}} = NM(v) \cup G(v) \cup M(v)_{\text{if GO}} \cup N(v)_{\text{if ORPHAN}} \setminus \{\text{failedHop}, \text{prevHop}\}$$

Nếu $V_{\text{local}} = \emptyset$ → không có láng giềng nào hữu ích → gửi RERR ngay.

**Bước 3: Phát LOCAL_RREQ (TTL = 1)**
Broadcast đến các láng giềng cụm trong vòng 1 hop. LOCAL_RREQ không được phép forward tiếp — nó chỉ hỏi trong bán kính 1 hop.

**Bước 4: Chờ LOCAL_RREP trong micro-timeout**
$$T_{\text{micro}} = 5\text{ ms}$$

- Nếu có `LOCAL_RREP` trong thời gian này: cài tuyến mới → giao hàng ngay
- Nếu hết timeout: coi sửa cục bộ thất bại → gửi RERR về upstream

### 7.4 RERR — Lan truyền thông báo lỗi ngược về nguồn

Khi sửa cục bộ thất bại:

```
Nút X (phát hiện lỗi)
  └─ SendRerr(dst, payload, protocol)
       ├─ Nếu X là nguồn: re-enqueue payload + SendRreq(dst)
       └─ Nếu X là relay: unicast RERR → prevHop(dst)

Nút Y (nhận RERR)
  ├─ Xóa tuyến qua X
  └─ Nếu Y có prevHop: tiếp tục forward RERR
     Nếu Y là nguồn gốc: re-enqueue + RREQ mới
```

RERR mang theo payload gốc để khi về đến nguồn, gói dữ liệu không bị mất — nó được re-inject vào hàng đợi và thử lại với RREQ mới.

### 7.5 Xác định upstream node (prevHopMap)

`m_prevHopMap[dst]` lưu địa chỉ IP của nút upstream (đã forward gói đến mình). Được điền theo thứ tự ưu tiên:

1. **MAC promiscuous** (`m_lastMacSender[dev]`) → resolve MAC→IP qua ARP cache
2. **ARP cache + reverse route** lookup
3. **Last resort**: `header.GetSource()` (chỉ đúng với 1-hop)

`prevHopMap` bị xóa tại mỗi Hard Flush vì đường ngược cũ không còn giá trị sau khi topology thay đổi.

---

## 8. Cơ chế Hard Flush

### 8.1 Mục đích

Trong mạng di động, bảng định tuyến tích lũy các tuyến cũ / không hợp lệ. Thay vì dùng TTL cho từng entry (phức tạp và có thể sai trong môi trường biến động nhanh), DPCR dùng **Hard Flush định kỳ**: xóa sạch toàn bộ bảng định tuyến sau mỗi `T_cycle`.

### 8.2 Chuỗi sự kiện Hard Flush

```
t = k × T_cycle
  DoHardFlush():
    ├─ Hủy orphan backoff đang chạy (tránh state corruption)
    ├─ Reset m_shadowState (tích lũy mới từ đầu)
    ├─ Xóa: m_rreqCache, m_pendingRreq, m_prevHopMap, m_macRetryCount
    ├─ PendingQueue.MarkWaitingNewCycle()
    ├─ PendingQueue.PruneExpiredEntries(maxRetry=3)
    │     → xóa entry có cycleRetryCount >= 3 (đích không thể đến được)
    ├─ Tăng m_hardFlushCycle
    └─ StartClusterSetup() → Phase 1 bắt đầu

  t = k × T_cycle + T_phase1 + T_phase2:
    ComputeNM():
      ├─ Swap shadow → main
      ├─ RT.Flush() [bỏ qua lần 1]
      └─ Re-trigger RREQ cho gói còn trong PendingQueue
```

### 8.3 Bảo toàn tính liên tục

Nhờ double-buffering, `m_clusterState` vẫn nguyên vẹn trong suốt 170 ms thiết lập cụm. Tuyến đường vẫn hoạt động bình thường cho đến khi `ComputeNM` hoán đổi nguyên tử.

---

## 9. Bảng định tuyến

### 9.1 Cấu trúc entry

```
RoutingTableEntry {
    destId    : IP đích
    nextHopId : IP next hop (1 hop láng giềng)
    hopCount  : số hop đến đích
}
```

**Không có trường TTL** — tuổi thọ tuyến đường được quản lý hoàn toàn bởi Hard Flush và xóa explicit khi phát hiện lỗi.

### 9.2 Chính sách cập nhật

- `AddEntry`: thêm mới, hoặc cập nhật nếu `hopCount` mới nhỏ hơn (best-path wins)
- `DeleteEntriesVia(nextHop)`: xóa tất cả entry đi qua một next hop cụ thể (khi liên kết đứt)
- `Flush()`: xóa toàn bộ bảng, trả về số entry bị xóa (cho metrics)

### 9.3 Tìm kiếm tuyến

`LookupRoute(dst)` trả về entry tương ứng nếu tồn tại, hoặc thông báo không tìm thấy. Không có cơ chế aging hay refresh — đơn giản và xác định.

---

## 10. Hàng đợi gói chờ tuyến

### 10.1 Cấu trúc entry

```
PendingQueueEntry {
    destId          : đích (khóa chính)
    payload         : dữ liệu gói (không gồm IP header)
    ipHeader        : IP header gốc (src, dst, protocol)
    ucb             : callback forward (null nếu là gói từ ứng dụng cục bộ)
    timestamp       : thời điểm enqueue (cho LRU)
    waitingNewCycle : đã được đánh dấu khi Hard Flush
    cycleRetryCount : số chu kỳ đã thử gửi lại mà không có tuyến
}
```

### 10.2 Chính sách

**ID-based Overwrite (ghi đè theo đích)**:
Khi có gói mới đến cùng `destId`, gói cũ bị thay thế nhưng `cycleRetryCount` được **kế thừa**. Điều này quan trọng: ngăn một đích không thể đến được chiếm hàng đợi mãi mãi ngay cả khi ứng dụng liên tục gửi gói mới.

**LRU Eviction (đẩy ra khi đầy)**:
Khi hàng đợi đầy và có `destId` hoàn toàn mới → entry cũ nhất (theo timestamp) bị đẩy ra nhường chỗ.

**Giới hạn retry theo chu kỳ**:
Tại mỗi Hard Flush, `PruneExpiredEntries(maxRetry=3)` tăng `cycleRetryCount` cho các entry đang chờ. Nếu `cycleRetryCount >= 3` thì entry bị xóa vĩnh viễn — đích coi như không thể đến được.

### 10.3 Phân biệt ucb null và non-null

| Trường hợp | `ucb` | Cách xả hàng đợi |
|---|---|---|
| Gói từ ứng dụng cục bộ | `null` | Gọi `l3->Send(...)` → re-trigger RouteOutput |
| Gói đang forward trung gian | non-null | Gọi `ucb(route, payload, ipHeader)` trực tiếp |

---

## 11. Mô hình toán học

### 11.1 Bầu chọn GO

Độc lập Bernoulli tại mỗi nút mỗi chu kỳ:

$$P(\text{nút } v \text{ thành GO}) = P_{GO} = 0.3$$

Kỳ vọng số GO trong mạng $n$ nút:

$$E[|\text{GO}|] = n \cdot P_{GO}$$

### 11.2 Điều kiện NM

$$u \in NM(v) \iff G(u) \setminus G(v) \neq \emptyset$$

### 11.3 Điều kiện orphan

$$\text{orphan}(v) \iff \left( G(v) = \emptyset \right) \wedge \left( \forall u \in N(v): G(u) = \emptyset \right)$$

### 11.4 Backoff orphan

$$d \sim U\!\left(0,\; CW_{\min} + \alpha \cdot |N(v)|\right)$$

$$CW_{\min} = 10\text{ ms}, \quad \alpha = 5\text{ ms/láng giềng}$$

### 11.5 Điều kiện forward RREQ (V_tx)

$$V_{\text{tx}}^{\text{GO}}(v, \text{sender}) = \bigl(M(v) \cup G(v)\bigr) \setminus \{\text{sender}\} \neq \emptyset$$

$$V_{\text{tx}}^{\text{GM}}(v, \text{sender}) = \bigl(G(v) \cup NM(v)\bigr) \setminus \{\text{sender}\} \neq \emptyset$$

### 11.6 Metric định tuyến

Hiện tại, DPCR dùng **hop count tối thiểu** làm metric duy nhất:

$$\text{metric}(path) = \text{hopCount}$$

Tuyến tốt nhất đến một đích = tuyến có `hopCount` nhỏ nhất.

> **Không có** trọng số theo chất lượng liên kết (SNR, ETX, RSSI), năng lượng pin, hay bất kỳ hàm suy giảm nào.

### 11.7 Giới hạn hop

$$\text{hopCount} \leq H_{\max} = 32$$

Áp dụng đồng nhất cho RREQ và RREP. Tác dụng: phát hiện sớm vòng lặp định tuyến, ngăn uint8_t tràn số.

### 11.8 Ngưỡng MAC retry

$$\text{retryCount}[\text{nextHop}] \geq K_{\max} = 3 \Rightarrow \text{đứt liên kết}$$

### 11.9 Chu kỳ Hard Flush

$$T_{\text{cycle}} \in \{4\text{ s (di động)},\; 10\text{–}30\text{ s (tĩnh)}\}$$

Cần cân chỉnh theo tốc độ di chuyển và bán kính phủ sóng thực tế. Quy tắc kinh nghiệm: $T_{\text{cycle}} \approx \text{thời gian sống trung bình của một liên kết}$.

---

## 12. Thu thập và đánh giá hiệu năng

### 12.1 Các chỉ số đo

| Chỉ số | Mô tả |
|---|---|
| `rreqCount` | Tổng số RREQ + LOCAL_RREQ đã phát |
| `controlBytes` | Tổng byte điều khiển (gồm overhead UDP + IP) |
| `dataOriginated` | Gói dữ liệu phát lần đầu bởi nguồn |
| `dataDelivered` | Gói đến đích thành công |
| `dataForwarded` | Lần forward tại nút trung gian |
| `totalE2eDelayMs` | Tổng độ trễ một chiều (ms) tích lũy |
| `localRepairSuccess` | Số lần sửa cục bộ thành công |
| `localRepairFailed` | Số lần sửa cục bộ thất bại |
| `hardFlushCount` | Số lần Hard Flush đã thực hiện |
| `hardFlushEntriesTotal` | Tổng entry bị xóa qua tất cả Hard Flush |

### 12.2 Công thức tính PDR và độ trễ

$$\text{PDR} = \frac{\text{dataDelivered}}{\text{dataOriginated}} \times 100\%$$

$$\text{Avg E2E Delay} = \frac{\sum \text{(thời gian giao hàng - thời gian gửi)}}{\text{dataDelivered}} \quad [\text{ms}]$$

Cả hai đều đo **một chiều** (nguồn → đích), không phải round-trip.

### 12.3 Cơ chế tránh đếm nhầm

- Mỗi gói được định danh bằng UID duy nhất.
- `m_originatedUids`: tập UID đã đếm vào `dataOriginated` — ngăn đếm 2 lần khi RERR re-inject gói qua `RouteOutput`.
- `m_sendTimes`: ánh xạ UID → thời điểm gửi — không bao giờ ghi đè để tránh reset timestamp khi re-enqueue.
- Khi gói được giao hoặc bị drop: cả hai entry đều bị xóa ngay để tránh memory leak.

---

## 13. Luồng xử lý gói tin từ đầu đến cuối

### 13.1 Nguồn có sẵn tuyến

```
Ứng dụng gửi gói
  → RouteOutput: tìm thấy tuyến
  → OnDataOriginated(uid)
  → IP layer gửi xuống
  → Các nút trung gian: RouteInput → OnDataForwarded → ucb(...)
  → Nút đích: RouteInput → lcb(...)
  → OnDataDelivered(uid) [delay = now - sendTime]
```

### 13.2 Nguồn chưa có tuyến

```
Ứng dụng gửi gói
  → RouteOutput: không tìm thấy tuyến
  → OnDataEnqueued(uid, now)
  → PendingQueue.Enqueue(gói)
  → SendRreq(dst) → broadcast RREQ
  → [RREQ lan qua V_tx nodes trong mạng]
  → Nút đích nhận RREQ → SendRrep
  → [RREP unicast ngược về nguồn, cài tuyến từng bước]
  → RecvRrep tại nguồn:
      - Cài tuyến đến dst
      - Drain PendingQueue → l3->Send(gói) → RouteOutput → OnDataOriginated(uid)
  → Gói đến đích → OnDataDelivered(uid)
```

### 13.3 Đứt liên kết trung gian

```
Nút X forward gói đến Y → Y không trả lời (MAC failure)
  → retryCount[Y] >= K_max
  → OnMacRetryExceeded(Y)
  → DeleteEntriesVia(Y)
  → StartLocalRepair(dst, pqe, Y, prevHop):
      - Kiểm tra shortcut trực tiếp
      - Broadcast LOCAL_RREQ (1 hop)
      → Chờ T_micro = 5ms
        [Có LOCAL_RREP] → cài tuyến mới → forward gói → OnDataDelivered
        [Hết timeout]   → SendRerr ngược về prevHop
  → RERR đi ngược về nguồn
  → Nguồn nhận RERR:
      - Re-enqueue gói gốc
      - Gửi RREQ mới để khám phá tuyến lại
```

---

## 14. Tham số cấu hình

| Tham số | Ký hiệu | Mặc định | Mô tả |
|---|---|---|---|
| `P_GO` | $P_{GO}$ | 0.3 | Xác suất một nút tự bầu GO mỗi chu kỳ |
| `T_phase1` | $T_{\text{ph1}}$ | 50 ms | Thời gian Phase 1 (SETUP_GO/GM) |
| `T_phase2` | $T_{\text{ph2}}$ | 120 ms | Thời gian Phase 2 (orphan backoff) |
| `T_cycle` | $T_{\text{cycle}}$ | 30 s | Chu kỳ Hard Flush (nên điều chỉnh theo môi trường) |
| `K_Max` | $K_{\max}$ | 3 | Số lần MAC retry trước khi coi liên kết đứt |
| `RreqCacheSize` | $C_{\text{rreq}}$ | 64 | Kích thước tối đa cache RREQ (LRU) |
| `MicroTimeout` | $T_{\text{micro}}$ | 5 ms | Thời gian chờ LOCAL_RREP trong Local Repair |
| `CW_min` | $CW_{\min}$ | 10 ms | Cửa sổ backoff tối thiểu cho orphan |
| `Alpha` | $\alpha$ | 5 ms | Hệ số mở rộng backoff theo số láng giềng |
| `PendingQueueMax` | — | 50 | Kích thước tối đa hàng đợi chờ tuyến |
| `MaxCycleRetry` | — | 3 | Số chu kỳ tối đa trước khi drop gói trong hàng đợi |
| `MaxHopCount` | $H_{\max}$ | 32 | Giới hạn hop cho RREQ và RREP |

---

