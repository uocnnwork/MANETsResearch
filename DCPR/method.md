# Đặc tả Thuật toán Định tuyến Phân cụm Phân tán Xác suất (DPCR)
**Tên tiếng Anh:** Distributed Probabilistic Clustering Routing Protocol

---

## 1. Mô hình Hệ thống và Biểu diễn Toán học

Thuật toán DPCR được xây dựng trên nền tảng Lý thuyết Đồ thị và Xác suất, thiết kế tối ưu hóa cho mạng Ad-hoc đa robot với mật độ thay đổi liên tục.

### 1.1 Mô hình Đồ thị Mạng
Mạng lưới robot được biểu diễn bằng đồ thị vô hướng $G = (V, E)$[cite: 3]:
*   **Tập các Node:** $V = \{v_1, v_2, ..., v_n\}$ với $n$ là tổng số robot[cite: 3].
*   **Tập Liên kết:** $E = \{(u, v) \mid d(u, v) \le R\}$ (trong đó $d(u,v)$ là khoảng cách không gian, $R$ là bán kính phủ sóng tối đa)[cite: 3].

Tập $V$ luôn được chia làm 2 tập rời rạc đại diện cho Cụm trưởng (GO) và Cụm thành viên (GM)[cite: 3]:
$$V = V_{GO} \cup V_{GM} \quad \text{và} \quad V_{GO} \cap V_{GM} = \emptyset$$

### 1.2 Lý thuyết Tập hợp trong Định tuyến
DPCR ứng dụng thao tác tập hợp để lọc Gateway, giảm thiểu bão quảng bá (Broadcast Storm)[cite: 3].
*   **Tại Cụm trưởng ($v \in V_{GO}$):** Quản lý tập láng giềng $NO(v) = \{u \in V_{GO} \mid u \in N(v)\}$ và tập thành viên $GM(v) = \{u \in V_{GM} \mid u \in N(v) \text{ và } v \in GO\_List(u)\}$[cite: 3].
*   **Tại Cụm thành viên ($v \in V_{GM}$):** Tự động lọc Gateway Biên giới $NM(v)$[cite: 3]:
$$NM(v) = \{u \in V_{GM} \mid u \in N(v) \text{ và } (GO\_List(u) \setminus GO\_List(v)) \neq \emptyset\}$$
Các node GM mà tập $NM(v) = \emptyset$ sẽ ở trạng thái câm lặng khi định tuyến[cite: 3].

---

## 2. Quá trình Thiết lập và Tự chữa lành Topology

Mạng DPCR hoạt động theo các chu kỳ (Cycle). Tại đầu mỗi chu kỳ, mạng thực hiện thiết lập lại đồ thị.

### 2.1 Chuyển giao và Xóa sạch (Swap & Hard Flush)
Khi chu kỳ $T_{cycle}$ bắt đầu, mạng **không** xóa Bảng định tuyến ngay lập tức. Thay vào đó, thuật toán kích hoạt pha Phân cụm (bốc thăm, gửi \`SETUP_GO\`, đếm $T_{setup}$) trong khi vẫn duy trì Bảng định tuyến của chu kỳ cũ như một **bộ đệm bóng**. Trong suốt $T_{setup}$, nếu có gói DATA sinh ra, gói vẫn được định tuyến trên bảng cũ — không bị mất[cite: 3].

Khi cửa sổ $T_{setup}$ kết thúc, các node GM sử dụng phương trình (6) trên tập dữ liệu của bộ đệm bóng để lọc Gateway Biên giới (**NM**). Sau đó, thuật toán thực hiện hoán đổi (Swap), ghi đè toàn bộ dữ liệu từ bộ đệm bóng sang bộ đệm chính. Chỉ tại thời điểm chuyển giao này, Bảng định tuyến $RT$ cũ mới chính thức bị xóa bỏ hoàn toàn (Hard Flush) để ép các luồng dữ liệu tiếp theo phải tìm đường trên một cấu trúc Backbone mới nhất[cite: 3]:
$$RT_u(t) = \emptyset \quad \text{tại } t = k \cdot T_{cycle} + T_{setup} \quad (k \in \mathbb{N})$$
Cơ chế này triệt tiêu các tuyến đường lỗi thời, giải phóng tối đa RAM, đồng thời loại bỏ hoàn toàn khoảng trống định tuyến (routing blackout) vốn xảy ra khi xóa bảng ngay tại $t = k \cdot T_{cycle}$[cite: 3].

### 2.2 Khởi tạo Phân tán
Vai trò ban đầu được thực thi hoàn toàn phân tán bằng hàm xác suất tĩnh không cần bản tin trao đổi[cite: 3]:
$$P(v_i \in V_{GO}) = P_{GO}, \quad P(v_i \in V_{GM}) = 1 - P_{GO}$$
*(Ví dụ: $P_{GO} = 0.3$ giúp giải phóng chu kỳ xử lý của vi điều khiển[cite: 3]).*
Sau đó, các GO phát quảng bá `SETUP_GO`, và các GM phản hồi bằng `SETUP_GM`[cite: 3].

### 2.3 Tự chữa lành Thích nghi (Adaptive Self-healing)
Để khắc phục tình trạng node mồ côi (Orphan) bị tách biệt sau khi bốc thăm, DPCR sử dụng bộ định thời tranh chấp thích nghi theo mật độ[cite: 3]. Khi $Orphan(v_i) = 1$, thời gian chờ là[cite: 3]:
$$T_{backoff} \sim \mathcal{U}(0, CW_{max})$$
Cửa sổ tranh chấp mở rộng tuyến tính theo lực lượng láng giềng[cite: 3]:
$$CW_{max} = CW_{min} + \alpha \times |N(v_i)|$$
Khi $T_{backoff} = 0$, node tự động đảo vai trò và phát quảng bá[cite: 3]. Quá trình này triệt tiêu đụng độ gói tin tại các vùng mật độ cao[cite: 3].

---

## 3. Thuật toán Tìm đường (Route Discovery)

DPCR là giao thức định tuyến theo yêu cầu (Reactive), nhưng tối ưu hóa lượng gói tin truy vấn (RREQ) vượt trội hơn AODV. 
Tập hợp các node được phép chuyển tiếp RREQ bị thu hẹp thành[cite: 3]:
$$V_{tx} = V_{GO} \cup \{v \in V_{GM} \mid NM(v) \neq \emptyset\}$$
Do đó, Overhead của hệ thống luôn nhỏ hơn AODV: $OH_{proposed} = |V_{tx}| < |V| = OH_{AODV}$[cite: 3].

**Cơ chế Shorter Path Overwrite:**
Khi một gói RREQ đến, node đối chiếu cặp `[Source_ID, RREQ_ID]` trong Cache[cite: 3]:
*   **Chưa từng nhận:** Lưu đường lùi, lưu $H(S, D)$ và phát tiếp[cite: 3].
*   **Đã từng nhận:** Cập nhật chi phí đường đi mới nhất: $H_{current} = \min(H_{current}, H_{new})$[cite: 3]. Nếu $H_{current}$ thay đổi, node ghi đè `Next_Hop_ID`[cite: 3]. Gói lặp lại luôn bị Drop để chống bão[cite: 3].

---

## 4. Bảo trì Tuyến và Tự chữa lành Cục bộ (Local Repair)

Để duy trì tổng độ trễ $E2E\_Delay \le 100\text{ ms}$ cho bầy đàn robot[cite: 3], DPCR không dội lỗi về Nguồn ngay lập tức khi mất liên kết.

### 4.1 Trigger Xuyên tầng (Cross-layer Trigger)
Sự kiện đứt gãy được lắng nghe trực tiếp từ Tầng MAC thông qua ngưỡng truyền lại[cite: 3]:
$$Trigger\_RERR(X, Y) = \begin{cases} 1, & \text{nếu } K_{retry} \ge K_{max} \\ 0, & \text{nếu } K_{retry} < K_{max} \end{cases}$$

### 4.2 Tiến trình Sửa lỗi Cục bộ
Khi mất liên kết $X \rightarrow Y$, node $X$ tuần tự thực thi[cite: 3]:
1.  **Direct Delivery Check:** Rà soát lại $N(X)$. Nếu Đích $D \in N(X)$, chuyển thẳng gói tin[cite: 3].
2.  **Thăm dò 1-hop (Local RREQ):** Nếu thất bại, phát gói `LOCAL_RREQ` (với TTL=1) giới hạn trong tập $V_{local} = NM(X) \cup NO(X)$[cite: 3]. Nếu có node $Z$ sở hữu tuyến tới $D$ phản hồi trong micro-timeout, cập nhật `Next_Hop = Z` và đi tiếp[cite: 3].
3.  **Hoàn trả Dữ liệu (Piggybacking Fallback):** Nếu không thể sửa lỗi cục bộ, đính kèm Payload gói lỗi vào bản tin báo lỗi `RERR` và dội ngược về Nguồn, sau đó giải phóng RAM[cite: 3]. Node nguồn sẽ nhét DATA vào Hàng đợi Mù đường chờ chu kỳ kế tiếp[cite: 3].

---

## 5. Tổ chức Bộ nhớ và Hàng đợi

*   **Bảng Định tuyến:** Cấu trúc `[Dest_ID, Next_Hop_ID, Hop_Count]`[cite: 3]. Không sử dụng cơ chế đếm lùi TTL riêng lẻ để tránh lãng phí RAM, mọi entry bị dọn dẹp qua cơ chế Cycle Hard Flush[cite: 3].
*   **Hàng đợi Mù đường (Pending Queue):** Dùng để bảo lưu dữ liệu đứt gãy, sử dụng cơ chế "ID-based Overwrite"[cite: 3]. Lệnh điều khiển mới sẽ ghi đè trực tiếp lên lệnh cũ có cùng `Dest_ID` để đảm bảo dữ liệu truyền đi luôn mang tính hiện thời cao nhất[cite: 3].
*   **Kích thước Header:** Tối ưu hóa siêu nhẹ chỉ 5 Bytes (`Frame_Type`, `Sender_ID`, `Target_ID`)[cite: 3].