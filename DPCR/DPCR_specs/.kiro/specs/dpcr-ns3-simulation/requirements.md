# Tài liệu Yêu cầu

## Giới thiệu

Project này xây dựng một chương trình mô phỏng NS3 đầy đủ cho thuật toán định tuyến **DPCR (Distributed Probabilistic Clustering Routing Protocol)** — Giao thức Định tuyến Phân cụm Phân tán Xác suất — được thiết kế cho mạng Ad-hoc đa robot với mật độ nút thay đổi liên tục.

Chương trình mô phỏng triển khai toàn bộ năm thành phần cốt lõi của DPCR trong môi trường NS3: (1) thiết lập phân cụm xác suất, (2) tự chữa lành topology, (3) khám phá tuyến có kiểm soát bão quảng bá, (4) bảo trì tuyến với sửa lỗi cục bộ, và (5) so sánh hiệu năng với AODV. Kiến trúc code tuân theo mẫu NS3 class-based tương tự `AodvExample`, sử dụng YansWifi, AdhocWifiMac và MobilityHelper.

---

## Bảng Thuật ngữ

- **Simulator**: Module điều phối trung tâm của chương trình mô phỏng NS3, chịu trách nhiệm chạy và dừng mô phỏng.
- **DpcrExample**: Lớp C++ chính đóng gói toàn bộ logic mô phỏng DPCR, tương đương `AodvExample` trong NS3.
- **DpcrProtocol**: Module giao thức định tuyến DPCR được cài đặt vào Internet Stack của NS3.
- **Node**: Một robot trong mạng Ad-hoc, được biểu diễn bởi đối tượng `ns3::Node`.
- **GO (Group Owner / Cụm trưởng)**: Node thuộc tập $V_{GO}$, có vai trò quản lý cụm và chuyển tiếp RREQ.
- **GM (Group Member / Cụm thành viên)**: Node thuộc tập $V_{GM}$, chỉ chuyển tiếp RREQ khi $NM(v) \neq \emptyset$.
- **Orphan (Node mồ côi)**: Node GM không kết nối được với bất kỳ GO nào sau giai đoạn thiết lập.
- **SETUP_GO**: Gói quảng bá do GO phát ra trong giai đoạn thiết lập phân cụm.
- **SETUP_GM**: Gói phản hồi do GM gửi về GO để đăng ký thành viên.
- **RREQ (Route Request)**: Gói yêu cầu tìm tuyến đường phát theo cơ chế quảng bá có kiểm soát.
- **RREP (Route Reply)**: Gói phản hồi tuyến đường gửi ngược về nguồn theo đường unicast.
- **RERR (Route Error)**: Gói báo lỗi tuyến đường, có thể mang kèm payload dữ liệu (Piggybacking).
- **LOCAL_RREQ**: Gói RREQ với TTL=1, chỉ phát trong phạm vi 1 hop khi sửa lỗi cục bộ.
- **RoutingTable**: Bảng định tuyến tại mỗi node, cấu trúc `[Dest_ID, Next_Hop_ID, Hop_Count]`.
- **PendingQueue**: Hàng đợi lưu tạm gói dữ liệu khi chưa có tuyến, dùng cơ chế ID-based Overwrite.
- **NO(v)**: Tập các GO láng giềng của node GO $v$.
- **NM(v)**: Tập các GM biên giới của node GM $v$ — các GM láng giềng thuộc ít nhất một GO khác.
- **GO_List(v)**: Danh sách các GO mà node $v$ đã nghe thấy SETUP_GO.
- **T_cycle**: Chu kỳ Hard Flush, thời gian xóa toàn bộ bảng định tuyến.
- **CW_max / CW_min**: Cửa sổ tranh chấp tối đa / tối thiểu dùng trong backoff của Orphan.
- **P_GO**: Xác suất tĩnh để một node tự chọn vai trò GO.
- **K_retry / K_max**: Số lần truyền lại hiện tại / ngưỡng kích hoạt RERR ở tầng MAC.
- **MetricsCollector**: Module thu thập và xuất các chỉ số hiệu năng trong quá trình mô phỏng.
- **YansWifiPhy**: Mô hình vật lý WiFi mặc định của NS3 dùng trong mô phỏng.
- **AdhocWifiMac**: Chế độ MAC không hạ tầng (ad-hoc) của NS3.

---

## Yêu cầu

### Yêu cầu 1: Cấu trúc Chương trình Mô phỏng

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn có một chương trình mô phỏng NS3 được tổ chức theo mẫu class-based chuẩn, để có thể dễ dàng cấu hình, chạy và mở rộng thử nghiệm.

#### Tiêu chí Chấp nhận

1. THE `DpcrExample` SHALL đóng gói toàn bộ logic mô phỏng bao gồm các phương thức `Configure()`, `Run()`, `Report()`, `CreateNodes()`, `CreateDevices()`, `InstallInternetStack()`, và `InstallApplications()`.
2. WHEN chương trình khởi động, THE `DpcrExample` SHALL cho phép cấu hình các tham số dòng lệnh bao gồm: số lượng node (`--size`), thời gian mô phỏng (`--time`), xác suất GO (`--pGO`), chu kỳ flush (`--cycle`), bật/tắt PCAP (`--pcap`), và bật/tắt in bảng định tuyến (`--printRoutes`).
3. THE `DpcrExample` SHALL thiết lập seed ngẫu nhiên cố định mặc định là `12345` để đảm bảo khả năng tái lập kết quả mô phỏng.
4. WHEN `Run()` được gọi, THE `Simulator` SHALL thực thi toàn bộ chuỗi: `CreateNodes()` → `CreateDevices()` → `InstallInternetStack()` → `InstallApplications()`, sau đó chạy cho đến khi hết `totalTime` giây.
5. IF cấu hình dòng lệnh không hợp lệ, THEN THE `DpcrExample` SHALL in thông báo lỗi và dừng chương trình với mã lỗi khác 0.

---

### Yêu cầu 2: Thiết lập Mạng và Thiết bị

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn mạng mô phỏng sử dụng WiFi ad-hoc với mô hình di động có thể cấu hình, để phản ánh đúng môi trường mạng robot thực tế.

#### Tiêu chí Chấp nhận

1. THE `DpcrExample` SHALL tạo đúng số lượng node theo tham số `--size` với giá trị mặc định là 20 node.
2. THE `DpcrExample` SHALL đặt tên từng node theo định dạng `"node-{i}"` sử dụng `ns3::Names`.
3. THE `DpcrExample` SHALL cấu hình thiết bị mạng sử dụng `YansWifiPhy`, `AdhocWifiMac`, và `YansWifiChannel` với mô hình suy hao mặc định.
4. THE `DpcrExample` SHALL cấu hình `WifiRemoteStationManager` ở chế độ `ConstantRateWifiManager` với `DataMode` là `OfdmRate6Mbps`.
5. WHERE tham số `--pcap` được bật, THE `DpcrExample` SHALL bật ghi PCAP trace cho tất cả thiết bị mạng.
6. THE `DpcrExample` SHALL cấp phát địa chỉ IP dải `10.0.0.0/8` cho tất cả giao tiếp mạng.
7. THE `DpcrExample` SHALL hỗ trợ hai mô hình di động: `ConstantPosition` (lưới cố định) và `RandomWaypoint` (di động ngẫu nhiên), cấu hình qua tham số `--mobility`.

---

### Yêu cầu 3: Khởi tạo Phân cụm Xác suất

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn mỗi node tự quyết định vai trò GO hoặc GM bằng xác suất độc lập, để kiểm chứng cơ chế phân tán không cần điều phối trung tâm.

#### Tiêu chí Chấp nhận

1. WHEN `InstallInternetStack()` được gọi, THE `DpcrProtocol` SHALL gán vai trò GO cho mỗi node với xác suất độc lập bằng `P_GO` (mặc định `0.3`), sử dụng bộ sinh số ngẫu nhiên riêng biệt cho mỗi node.
2. WHEN một node được gán vai trò GO, THE `DpcrProtocol` SHALL phát gói `SETUP_GO` quảng bá đến tất cả láng giềng trong bán kính phủ sóng `R` trong vòng `T_setup` giây đầu mô phỏng.
3. WHEN một node GM nhận được `SETUP_GO` từ GO $v$, THE `DpcrProtocol` SHALL thêm $v$ vào `GO_List` của node GM đó và phản hồi bằng gói `SETUP_GM` unicast về $v$.
4. WHEN một node GO nhận được `SETUP_GM` từ GM $u$, THE `DpcrProtocol` SHALL thêm $u$ vào tập thành viên `GM(v)` và cập nhật bảng cụm.
5. THE `DpcrProtocol` SHALL tính toán tập `NM(v)` cho mỗi GM $v$: `NM(v)` gồm tất cả GM láng giềng $u$ mà `GO_List(u) \ GO_List(v) ≠ ∅`.
6. THE `DpcrProtocol` SHALL đánh dấu mỗi GM có `NM(v) = ∅` là "câm lặng" (silent) và không cho phép node đó chuyển tiếp RREQ trong chu kỳ hiện tại.
7. WHERE tham số `--printRoutes` được bật, THE `DpcrProtocol` SHALL xuất trạng thái phân cụm (vai trò, GO_List, NM) của tất cả node ra file `dpcr.cluster` tại thời điểm `T_setup`.

---

### Yêu cầu 4: Tự chữa lành Topology — Xử lý Node Mồ côi

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn node bị cô lập sau giai đoạn bốc thăm có thể tự khôi phục vai trò, để mạng không bị phân mảnh do yếu tố may rủi trong khởi tạo xác suất.

#### Tiêu chí Chấp nhận

1. WHEN kết thúc giai đoạn `T_setup` mà một node GM không có GO nào trong `GO_List`, THE `DpcrProtocol` SHALL đánh dấu node đó là `Orphan`.
2. WHEN một node có trạng thái `Orphan`, THE `DpcrProtocol` SHALL khởi động bộ định thời backoff với thời gian $T_{backoff}$ lấy mẫu đều từ khoảng $[0, CW_{max}]$.
3. THE `DpcrProtocol` SHALL tính `CW_max = CW_min + α × |N(v)|`, trong đó `|N(v)|` là số láng giềng nghe thấy tại thời điểm đó, `CW_min` mặc định là `10 ms`, `α` mặc định là `5 ms`.
4. WHEN bộ định thời backoff của node Orphan hết hạn, THE `DpcrProtocol` SHALL đổi vai trò node đó thành GO và phát quảng bá `SETUP_GO` trong bán kính phủ sóng `R`.
5. WHEN một node GM nhận `SETUP_GO` từ node vừa đổi vai trò, THE `DpcrProtocol` SHALL cập nhật `GO_List` và tập `NM` theo đúng công thức trong Yêu cầu 3.
6. THE `DpcrProtocol` SHALL đảm bảo mỗi node chỉ xử lý trạng thái `Orphan` tối đa một lần trong mỗi chu kỳ `T_cycle`.

---
### Yêu cầu 5: Hard Flush — Xóa Bảng Định tuyến Theo Chu kỳ

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn toàn bộ bảng định tuyến được xóa đồng bộ theo chu kỳ, để kiểm chứng cơ chế tiết kiệm RAM và loại bỏ tuyến lỗi thời trong mạng robot di động.

#### Tiêu chí Chấp nhận

1. THE `DpcrProtocol` SHALL xóa đồng bộ toàn bộ `RoutingTable` tại tất cả node tại các mốc thời gian $t = k \times T_{cycle}$ với $k = 1, 2, 3, \ldots$, trong đó `T_cycle` mặc định là `30 s`.
2. WHEN Hard Flush xảy ra, THE `DpcrProtocol` SHALL đồng thời xóa `GO_List`, tập `NM(v)`, tập `GM(v)` và khởi động lại giai đoạn thiết lập phân cụm (Yêu cầu 3).
3. WHEN Hard Flush xảy ra, THE `DpcrProtocol` SHALL di chuyển tất cả gói đang chờ trong `PendingQueue` sang trạng thái "chờ chu kỳ mới" thay vì hủy ngay.
4. THE `DpcrProtocol` SHALL không sử dụng bộ đếm TTL riêng lẻ cho từng entry trong `RoutingTable`; việc dọn dẹp entry duy nhất thông qua Hard Flush.
5. WHERE tham số `--printRoutes` được bật, THE `DpcrProtocol` SHALL ghi log thời điểm Hard Flush và số lượng entry bị xóa ra file `dpcr.flush`.

---

### Yêu cầu 6: Khám phá Tuyến Đường — RREQ có Kiểm soát Bão Quảng bá

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn quá trình tìm tuyến giới hạn số node chuyển tiếp RREQ so với AODV, để đo lường và kiểm chứng mức giảm overhead trên mạng.

#### Tiêu chí Chấp nhận

1. WHEN một node nguồn cần gửi dữ liệu đến đích và không có tuyến trong `RoutingTable`, THE `DpcrProtocol` SHALL phát gói `RREQ` chứa `[Source_ID, Dest_ID, RREQ_ID, Hop_Count=0]`.
2. THE `DpcrProtocol` SHALL chỉ cho phép node chuyển tiếp `RREQ` nếu node đó thuộc tập $V_{tx} = V_{GO} \cup \{v \in V_{GM} \mid NM(v) \neq \emptyset\}$; các node GM câm lặng SHALL drop gói RREQ nhận được.
3. WHEN một node trong $V_{tx}$ nhận `RREQ` với cặp `[Source_ID, RREQ_ID]` chưa từng thấy, THE `DpcrProtocol` SHALL lưu đường lùi (reverse path) tới nguồn, tăng `Hop_Count` lên 1 và phát tiếp (quảng bá).
4. WHEN một node trong $V_{tx}$ nhận `RREQ` với cặp `[Source_ID, RREQ_ID]` đã từng thấy và `Hop_Count_new < Hop_Count_current`, THE `DpcrProtocol` SHALL cập nhật `Hop_Count_current = Hop_Count_new` và ghi đè `Next_Hop` trên đường lùi (Shorter Path Overwrite).
5. WHEN một node trong $V_{tx}$ nhận `RREQ` với cặp `[Source_ID, RREQ_ID]` đã từng thấy và `Hop_Count_new >= Hop_Count_current`, THE `DpcrProtocol` SHALL drop gói RREQ đó để chống bão quảng bá.
6. WHEN node đích nhận `RREQ`, THE `DpcrProtocol` SHALL gửi gói `RREP` unicast ngược về nguồn theo đường lùi đã lưu, chứa `[Dest_ID, Source_ID, Hop_Count]`.
7. WHEN node nguồn nhận `RREP`, THE `DpcrProtocol` SHALL ghi vào `RoutingTable` entry `[Dest_ID, Next_Hop_ID, Hop_Count]` và bắt đầu gửi dữ liệu.
8. THE `DpcrProtocol` SHALL lưu RREQ Cache bằng cặp `[Source_ID, RREQ_ID]` với kích thước tối đa `RREQ_CACHE_SIZE` entry; khi đầy SHALL dùng chính sách LRU để giải phóng.

---

### Yêu cầu 7: Bảo trì Tuyến — Cross-layer Trigger từ Tầng MAC

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn sự kiện đứt gãy liên kết được phát hiện trực tiếp từ tầng MAC thông qua ngưỡng truyền lại, để kích hoạt sửa lỗi nhanh hơn so với cơ chế timeout ở tầng mạng.

#### Tiêu chí Chấp nhận

1. THE `DpcrProtocol` SHALL đăng ký callback theo dõi số lần truyền lại MAC (`K_retry`) cho mỗi liên kết `(X, Y)` đang hoạt động.
2. WHEN `K_retry` của liên kết `(X, Y)` đạt ngưỡng `K_max` (mặc định `3`), THE `DpcrProtocol` SHALL kích hoạt tiến trình sửa lỗi cục bộ cho liên kết `X → Y`.
3. THE `DpcrProtocol` SHALL xóa entry `[Dest_ID qua Y, Next_Hop_ID=Y, *]` khỏi `RoutingTable` tại node `X` ngay khi phát hiện liên kết `X → Y` đứt gãy.
4. THE `DpcrProtocol` SHALL không gửi thêm gói dữ liệu qua liên kết `X → Y` sau khi đã xác nhận đứt gãy, cho đến khi tuyến mới được thiết lập.

---

### Yêu cầu 8: Bảo trì Tuyến — Tiến trình Sửa lỗi Cục bộ (Local Repair)

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn node phát hiện đứt gãy tự thử sửa tuyến trong phạm vi cục bộ trước khi dội lỗi về nguồn, để giảm tổng độ trễ end-to-end dưới 100 ms cho bầy đàn robot.

#### Tiêu chí Chấp nhận

1. WHEN liên kết `X → Y` đứt gãy và đích `D` của gói đang truyền thuộc `N(X)` (láng giềng trực tiếp), THE `DpcrProtocol` SHALL chuyển gói trực tiếp đến `D` mà không cần tìm tuyến lại.
2. WHEN liên kết `X → Y` đứt gãy và đích `D` không thuộc `N(X)`, THE `DpcrProtocol` SHALL phát gói `LOCAL_RREQ` với `TTL=1` đến tập $V_{local} = NM(X) \cup NO(X)$.
3. WHEN một node `Z` trong $V_{local}$ có tuyến hợp lệ đến `D` trong `RoutingTable`, THE node `Z` SHALL phản hồi `LOCAL_RREP` unicast về `X` trong thời gian `micro_timeout` (mặc định `5 ms`).
4. WHEN node `X` nhận `LOCAL_RREP` từ `Z` trong thời gian `micro_timeout`, THE `DpcrProtocol` SHALL cập nhật `Next_Hop = Z` cho đích `D` trong `RoutingTable` và tiếp tục truyền gói.
5. WHEN không có `LOCAL_RREP` nào đến trong thời gian `micro_timeout`, THE `DpcrProtocol` SHALL đính kèm payload của gói lỗi vào bản tin `RERR` (Piggybacking) và gửi `RERR` ngược về node nguồn theo đường lùi.
6. WHEN node nguồn nhận `RERR` với payload đính kèm, THE `DpcrProtocol` SHALL đưa payload đó vào `PendingQueue` với key `Dest_ID` và chờ chu kỳ `T_cycle` kế tiếp.
7. IF `PendingQueue` đã có entry với cùng `Dest_ID`, THEN THE `DpcrProtocol` SHALL ghi đè entry cũ bằng payload mới nhất (ID-based Overwrite) để đảm bảo dữ liệu điều khiển luôn mang tính hiện thời.

---
### Yêu cầu 9: Tổ chức Bộ nhớ và Hàng đợi

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn cấu trúc dữ liệu nội tại của DPCR tuân theo đặc tả thiết kế nhẹ, để kiểm chứng tiêu thụ bộ nhớ trên vi điều khiển hạn chế tài nguyên.

#### Tiêu chí Chấp nhận

1. THE `DpcrProtocol` SHALL biểu diễn mỗi entry `RoutingTable` bằng đúng ba trường `[Dest_ID, Next_Hop_ID, Hop_Count]` và không thêm trường TTL riêng lẻ vào cấu trúc này.
2. THE `DpcrProtocol` SHALL biểu diễn mỗi header gói tin DPCR bằng đúng ba trường `[Frame_Type (1 byte), Sender_ID (2 bytes), Target_ID (2 bytes)]` với tổng kích thước là `5 bytes`.
3. THE `PendingQueue` SHALL lưu tối đa `PENDING_QUEUE_SIZE` entry (mặc định `10`); mỗi entry gồm `[Dest_ID, Payload, Timestamp]`.
4. WHEN một entry mới được thêm vào `PendingQueue` với `Dest_ID` đã tồn tại, THE `PendingQueue` SHALL ghi đè toàn bộ entry cũ bằng entry mới (ID-based Overwrite).
5. IF `PendingQueue` đầy và cần thêm entry với `Dest_ID` chưa tồn tại, THEN THE `PendingQueue` SHALL loại bỏ entry có `Timestamp` cũ nhất để nhường chỗ.

---

### Yêu cầu 10: Thu thập và Xuất Chỉ số Hiệu năng

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn chương trình tự động thu thập các chỉ số hiệu năng trong suốt quá trình mô phỏng, để có dữ liệu so sánh định lượng giữa DPCR và AODV.

#### Tiêu chí Chấp nhận

1. THE `MetricsCollector` SHALL đếm tổng số gói RREQ được phát trong toàn bộ mô phỏng cho cả hai giao thức.
2. THE `MetricsCollector` SHALL tính tổng số byte overhead mạng (RREQ + RREP + RERR + SETUP_GO + SETUP_GM) cho từng giao thức.
3. THE `MetricsCollector` SHALL tính tỷ lệ gói dữ liệu được giao thành công (Packet Delivery Ratio — PDR) cho từng giao thức với công thức `PDR = (gói nhận được / gói gửi đi) × 100%`.
4. THE `MetricsCollector` SHALL đo độ trễ end-to-end trung bình (ms) cho từng gói dữ liệu được giao thành công.
5. THE `MetricsCollector` SHALL đếm số lần Local Repair thành công và thất bại.
6. THE `MetricsCollector` SHALL đếm số lần Hard Flush xảy ra và số entry bị xóa mỗi lần.
7. WHEN mô phỏng kết thúc, THE `MetricsCollector` SHALL xuất toàn bộ chỉ số ra file `dpcr-metrics.csv` với định dạng: `metric_name, dpcr_value, aodv_value`.
8. WHEN mô phỏng kết thúc, THE `DpcrExample` SHALL in bảng so sánh tóm tắt ra `stdout` bao gồm tất cả chỉ số từ tiêu chí 1–6.

---

### Yêu cầu 11: So sánh Song song với AODV

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn chạy DPCR và AODV trên cùng một kịch bản topology và traffic, để so sánh hiệu năng khách quan theo cùng điều kiện thực nghiệm.

#### Tiêu chí Chấp nhận

1. THE `DpcrExample` SHALL hỗ trợ tham số `--compareAodv` cho phép chạy đồng thời hai mô phỏng song song: một dùng `DpcrProtocol` và một dùng `AodvHelper` trên cùng cấu hình node, vị trí và traffic.
2. WHERE `--compareAodv` được bật, THE `DpcrExample` SHALL dùng cùng seed ngẫu nhiên, cùng số lượng node, cùng mô hình di động và cùng chuỗi gói dữ liệu ứng dụng cho cả hai mô phỏng.
3. WHERE `--compareAodv` được bật, THE `DpcrExample` SHALL xuất file PCAP riêng biệt: tiền tố `dpcr-` cho mô phỏng DPCR và tiền tố `aodv-` cho mô phỏng AODV.
4. WHERE `--compareAodv` được bật, THE `MetricsCollector` SHALL ghi số liệu của cả hai giao thức vào cùng file `dpcr-metrics.csv`.

---

### Yêu cầu 12: Kịch bản Ứng dụng Mô phỏng

**User Story:** Với tư cách là nhà nghiên cứu, tôi muốn mô phỏng có kịch bản traffic cụ thể phản ánh truyền lệnh điều khiển trong bầy đàn robot, để kết quả đo lường có ý nghĩa thực tiễn.

#### Tiêu chí Chấp nhận

1. THE `DpcrExample` SHALL cài đặt ứng dụng `UdpClient/UdpServer` hoặc `OnOffApplication` để truyền dữ liệu từ node nguồn (node 0) đến node đích (node `size-1`) trong suốt thời gian mô phỏng.
2. THE `DpcrExample` SHALL cấu hình tốc độ gửi mặc định là `512 bps` với kích thước gói `64 bytes`, mô phỏng lệnh điều khiển nhỏ của robot.
3. WHEN 1/3 thời gian mô phỏng đã trôi qua, THE `DpcrExample` SHALL di chuyển một node trung gian (node `size/2`) ra khỏi vùng phủ sóng để kiểm tra cơ chế sửa lỗi.
4. THE `DpcrExample` SHALL ghi lại thời điểm mất liên kết và thời điểm tuyến được khôi phục vào file log `dpcr-repair.log`.
5. WHERE tham số `--printRoutes` được bật, THE `DpcrExample` SHALL dump bảng định tuyến của tất cả node vào file `dpcr.routes` tại thời điểm `T_setup + 2 s` và tại mỗi mốc `T_cycle`.

---

### Yêu cầu 13: Tính Đúng đắn của Bộ tuần tự hóa Gói tin DPCR

**User Story:** Với tư cách là nhà phát triển, tôi muốn cấu trúc header gói tin DPCR được tuần tự hóa và giải tuần tự hóa chính xác, để đảm bảo tính toàn vẹn của giao thức khi truyền qua NS3 Packet.

#### Tiêu chí Chấp nhận

1. THE `DpcrHeader` SHALL triển khai phương thức `Serialize()` và `Deserialize()` theo chuẩn NS3 `Header` interface.
2. THE `DpcrHeader` SHALL có kích thước tuần tự hóa đúng bằng `5 bytes` theo đặc tả (1 byte `Frame_Type` + 2 bytes `Sender_ID` + 2 bytes `Target_ID`).
3. FOR ALL `DpcrHeader` hợp lệ, tuần tự hóa rồi giải tuần tự hóa SHALL tạo ra đối tượng tương đương về giá trị tất cả các trường (tính chất round-trip).
4. IF `DpcrHeader` nhận được có `Frame_Type` không thuộc tập hợp hợp lệ `{SETUP_GO, SETUP_GM, RREQ, RREP, RERR, LOCAL_RREQ, LOCAL_RREP}`, THEN THE `DpcrProtocol` SHALL drop gói và ghi log cảnh báo.

---
### Yêu cầu 14: Kiểm thử và Xác minh

**User Story:** Với tư cách là nhà phát triển, tôi muốn có các bài kiểm thử tự động xác minh hành vi cốt lõi của DPCR, để phát hiện lỗi hồi quy khi thay đổi code.

#### Tiêu chí Chấp nhận

1. THE `DpcrExample` SHALL có một test script kiểm tra rằng trong topology tuyến tính 10 node (khoảng cách 50 m, bán kính phủ sóng 60 m), tỷ lệ gói GO sau khởi tạo nằm trong khoảng `[0.1, 0.6]` trên 100 lần chạy với seed khác nhau.
2. THE `DpcrProtocol` SHALL có bài kiểm thử xác minh rằng số node chuyển tiếp RREQ ($|V_{tx}|$) luôn nhỏ hơn tổng số node $|V|$ trong mọi kịch bản mô phỏng có ít nhất một GM câm lặng.
3. THE `DpcrProtocol` SHALL có bài kiểm thử xác minh tính chất round-trip của `DpcrHeader`: với mọi bộ giá trị `(Frame_Type, Sender_ID, Target_ID)` hợp lệ, `Deserialize(Serialize(header)) == header`.
4. THE `DpcrProtocol` SHALL có bài kiểm thử xác minh cơ chế ID-based Overwrite: khi thêm hai entry có cùng `Dest_ID` vào `PendingQueue`, chỉ entry thứ hai được giữ lại.
5. THE `DpcrProtocol` SHALL có bài kiểm thử xác minh Hard Flush: sau khi `T_cycle` trôi qua, `RoutingTable` tại tất cả node có kích thước bằng `0`.

---

## Tóm tắt Yêu cầu

| # | Tên Yêu cầu | Mức độ ưu tiên |
|---|---|---|
| 1 | Cấu trúc Chương trình Mô phỏng | Cao |
| 2 | Thiết lập Mạng và Thiết bị | Cao |
| 3 | Khởi tạo Phân cụm Xác suất | Cao |
| 4 | Tự chữa lành — Xử lý Node Mồ côi | Cao |
| 5 | Hard Flush Theo Chu kỳ | Cao |
| 6 | Khám phá Tuyến — RREQ có Kiểm soát | Cao |
| 7 | Bảo trì Tuyến — Cross-layer Trigger | Cao |
| 8 | Bảo trì Tuyến — Local Repair | Cao |
| 9 | Tổ chức Bộ nhớ và Hàng đợi | Trung bình |
| 10 | Thu thập và Xuất Chỉ số Hiệu năng | Cao |
| 11 | So sánh Song song với AODV | Trung bình |
| 12 | Kịch bản Ứng dụng Mô phỏng | Cao |
| 13 | Tính Đúng đắn của Bộ tuần tự hóa | Cao |
| 14 | Kiểm thử và Xác minh | Trung bình |
