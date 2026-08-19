# Đề xuất Distributed Probabilistic Clustering Routing Protocol (DPCR)

## 1. Mô hình Hệ thống và Biểu diễn Toán học

### 1.1. Mô hình Mạng
Mạng lưới Ad-hoc của robot được biểu diễn bằng một đồ thị vô hướng $G = (V, E)$:
* **Tập các Node:** $V = \{v_1, v_2, ..., v_n\}$ với $n$ là tổng số robot trong hệ thống.
* **Tập các Liên kết:** $E = \{ (u, v) \mid d(u, v) \le R \}$, trong đó $d(u,v)$ là khoảng cách không gian giữa $u$ và $v$, $R$ là bán kính phủ sóng vô tuyến tối đa.

Tại bất kỳ chu kỳ thiết lập mạng nào, tập $V$ được chia làm 2 tập con rời rạc đại diện cho vai trò Cụm trưởng (GO) và Cụm thành viên (GM):
$$V = V_{GO} \cup V_{GM} \quad \text{và} \quad V_{GO} \cap V_{GM} = \emptyset$$

### 1.2. Khởi tạo và Tự chữa lành mạng
Pha khởi tạo vai trò ban đầu được thực thi bằng hàm bốc thăm ngẫu nhiên cho mọi node $v_i \in V$:
$$P(v_i \in V_{GO}) = P_{GO}, \quad P(v_i \in V_{GM}) = 1 - P_{GO}$$

Trong đó, $P_{GO} \in (0, 1)$ là tham số tĩnh được cấu hình trước tùy thuộc vào kịch bản vận hành và mật độ bầy đàn dự kiến (ví dụ: $P_{GO} = 0.3$). Việc sử dụng hằng số cấu hình tĩnh giúp giải phóng chu kỳ xử lý của vi điều khiển thay vì tính toán liên tục, đồng thời cho phép người triển khai linh hoạt tinh chỉnh thông số trước khi thực thi nhiệm vụ.

Để giải quyết vấn đề các node ngẫu nhiên khởi tạo vai trò gặp trường hợp không tìm được hàng xóm nào khác vai trò kết nối với nó, bị tách biệt hoàn toàn khỏi phần còn lại của mạng, thuật toán khởi tạo một bộ định thời tranh chấp thích nghi theo mật độ. Điều kiện Orphan được xác định như sau: node GM $v_i$ là Orphan khi **cả vùng lân cận của nó** không có kết nối với bất kỳ GO nào:
$$Orphan(v_i) = 1 \iff GO\_List(v_i) = \emptyset \;\text{ và }\; \forall u \in N(v_i): GO\_List(u) = \emptyset$$

Lưu ý: một GM có GO_List rỗng nhưng hàng xóm biết GO thì **không phải Orphan** — nó là GM biên giới với $NM \neq \emptyset$, vẫn tham gia định tuyến bình thường. Khi $Orphan(v_i) = 1$, node tính toán thời gian chờ ngẫu nhiên để tránh đụng độ gói tin:
$$T_{backoff} \sim \mathcal{U}(0, CW_{max})$$

Trong đó, Cửa sổ tranh chấp tối đa $CW_{max}$ là một hàm tuyến tính tỷ lệ thuận với mật độ láng giềng cục bộ:
$$CW_{max} = CW_{min} + \alpha \times |N(v_i)|$$

Với $CW_{min}$ là thời gian tranh chấp cơ sở và $\alpha$ là hệ số phạt mật độ. 
Cơ chế này đảm bảo: ở khu vực mật độ thưa, độ trễ chữa lành mạng được giảm thiểu tối đa; ngược lại ở khu vực dày đặc, dải thời gian chờ được mở rộng tự động để phân tán xác suất phát sóng, tối ưu hóa quá trình tái thiết lập cụm. Nếu trong thời gian đếm ngược, $v_i$ nhận được kết nối hợp lệ làm $Orphan(v_i) = 0$, bộ đếm bị hủy. Khi $T_{backoff} = 0$, node $v_i$ đảo vai trò giữa GO/GM và phát quảng bá.

### 1.3. Lý thuyết Tập hợp cho Bảng Định tuyến
Thuật toán sử dụng Lý thuyết Tập hợp để lọc Gateway, đảm bảo Overhead thấp nhất.
Tại node Cụm trưởng $v \in V_{GO}$, danh sách của nó chứa:
* **Cụm thành viên trực thuộc ($GM\_List$):** $GM(v) = \{ u \in V_{GM} \mid u \in N(v) \text{ và } v \in GO\_List(u) \}$
* **Cụm trưởng hàng xóm ($NO$):** $NO(v) = \{ u \in V_{GO} \mid u \in N(v) \}$

Tại node Cụm thành viên $v \in V_{GM}$, thuật toán lọc Gateway Biên giới ($NM$) câm lặng:
$$NM(v) = \{ u \in V_{GM} \mid u \in N(v) \text{ và } (GO\_List(u) \setminus GO\_List(v)) \neq \emptyset \}$$

*(Giải thích: Láng giềng $u$ sẽ bị thêm vào $NM(v)$ nếu $u$ đang gia nhập ít nhất một Cụm trưởng không nằm trong danh sách Cụm trưởng của $v$.)*

### 1.4. Phân tích Hiệu năng (Performance Metric Analysis)
Khác với giao thức AODV nơi mọi node đều phải phát RREQ ($OH_{AODV} = |V|$), thuật toán đề xuất chỉ cho phép các GO và các GM đóng vai trò Biên giới ($NM \neq \emptyset$) được quyền phát. Tập các node phát RREQ ($V_{tx}$) là:
$$V_{tx} = V_{GO} \cup \{ v \in V_{GM} \mid NM(v) \neq \emptyset \}$$

Bất đẳng thức chứng minh thuật toán tối ưu băng thông vô tuyến:
$$OH_{proposed} = |V_{tx}| < |V| = OH_{AODV}$$

Để đáp ứng yêu cầu truyền nhận liên tục của robot bầy đàn, tổng độ trễ End-to-End từ Nguồn đến Đích bị chặn trên:
$$E2E\_Delay = T_{setup} + T_{route} + T_{data} \le 100 \text{ ms}$$

---

## 2. Mô tả Thuật toán Định tuyến

### 2.1. Phân vai trò và Khởi tạo mạng (Topology Setup)
Thuật toán thiết lập mạng hoạt động theo các bước sau vào đầu mỗi chu kỳ $T_{cycle}$:

* **Quản lý trạng thái bằng Bộ đệm bóng (Shadow Buffering):** Khi bắt đầu chu kỳ phân cụm mới, hệ thống không xóa ngay bảng định tuyến và danh sách hàng xóm cũ nhằm ngăn ngừa rủi ro rớt gói (Packet Drop). Thay vào đó, thuật toán thực hiện xóa mềm (Soft Reset) trên một bộ đệm phụ (Shadow Buffers) để chuẩn bị thu thập thông tin cấu trúc mới. Trong suốt cửa sổ thời gian thiết lập $T_{setup}$, hệ thống vẫn định tuyến các gói dữ liệu và bản tin tìm đường dựa trên cấu trúc mạng của chu kỳ trước (cơ chế Make-Before-Break).

* **Khởi tạo ngẫu nhiên:** Theo xác suất thiết lập ở phương trình (2).

* **Quảng bá Cụm trưởng (GO Broadcast):** GO phát gói tin `SETUP_GO`. Các node lân cận nghe được ghi nhận GO đó vào bộ đệm bóng:
    * Nếu node nhận là **GO** khác: ghi sender vào danh sách **NO** (Neighbor Owner).
    * Nếu node nhận là **GM**: ghi sender vào bộ đệm bóng **GO_List** của mình.

* **Phản hồi gia nhập (GM Broadcast):** GM đóng gói danh sách **GO_List** hiện tại của mình (bộ đệm bóng) vào payload và **phát quảng bá** gói `SETUP_GM` cho tất cả hàng xóm. Mọi node lân cận nghe được đều xử lý như sau:
    * Nếu node nhận là **GO**: ghi sender vào danh sách **GM_List** (thành viên trực thuộc).
    * Nếu node nhận là **GM**: kiểm tra điều kiện Gateway Biên giới — nếu `GO_List(sender) \ GO_List(mình) ≠ ∅` thì đưa sender vào bộ đệm bóng **NM** (Neighbor Member). Điều này có nghĩa là sender kết nối sang ít nhất một cụm khác, đóng vai trò cầu nối liên cụm.

    Lưu ý: GM với **GO_List rỗng** vẫn phát `SETUP_GM` (payload mang danh sách rỗng). Hàng xóm nhận được sẽ không đưa GM đó vào NM của mình, nhưng GM đó vẫn có thể nhận được thông tin cụm từ hàng xóm khác.

* **Xác định Orphan:** Sau khi kết thúc $T_{setup}$, một node GM bị coi là **Orphan thực sự** khi và chỉ khi:
    $$Orphan(v) = 1 \iff GO\_List(v) = \emptyset \;\text{ và }\; \forall u \in N(v): GO\_List(u) = \emptyset$$
    Tức là không có node nào trong vùng lân cận biết về bất kỳ GO nào — cả nhóm bị cô lập hoàn toàn khỏi backbone. Node GM chỉ có GO_List rỗng nhưng hàng xóm biết GO thì **không phải orphan** — nó là GM biên giới hợp lệ với NM ≠ ∅, vẫn tham gia định tuyến bình thường. Khi $Orphan(v) = 1$, node kích hoạt bộ định thời tranh chấp thích nghi (phương trình 3). Nếu trong thời gian đếm ngược nhận được `SETUP_GO` hoặc `SETUP_GM` từ node biết GO mới, bộ đếm bị hủy.

* **Chuyển giao và Xóa sạch (Swap & Hard Flush):** Khi cửa sổ $T_{setup}$ kết thúc, thuật toán thực hiện hoán đổi (Swap), ghi đè toàn bộ dữ liệu từ bộ đệm bóng sang bộ đệm chính. Chỉ tại thời điểm chuyển giao này, Bảng định tuyến $RT$ cũ mới chính thức bị xóa bỏ hoàn toàn (Hard Flush) để ép các luồng dữ liệu tiếp theo phải tìm đường trên một cấu trúc Backbone mới nhất:
    $$RT_u(t) = \emptyset \quad \text{tại } t = k \cdot T_{cycle} + T_{setup} \quad (k \in \mathbb{N})$$

### 2.2. Thuật toán Tìm đường (Route Discovery)
* Node $S$ phát RREQ cho tất cả phần tử trong cấu trúc cụm hiện tại của nó.
* **Cơ chế Chống lặp và Cập nhật đường ngắn hơn (Shorter Path Overwrite):** Node đối chiếu cặp `[Source_ID, RREQ_ID]` trong bộ đệm Cache. Gọi $H(S, D)$ là hàm chi phí (số bước nhảy) từ nguồn đến đích:
    * *Nếu chưa từng nhận:* Ghi lại *Đường lùi (Reverse Path)*, lưu $H(S, D)$ hiện tại và phát tiếp RREQ.
    * *Nếu đã từng nhận:* Cập nhật trọng số tuyến đường để đảm bảo tính hội tụ về đường đi ngắn nhất:
        $$H_{current}(S, D) = \min \big( H_{current}(S, D), H_{new}(S, D) \big)$$
        Nếu điều kiện phương trình (10) làm thay đổi $H_{current}$, node **Ghi đè (Overwrite)** `Next_Hop_ID` bằng `Sender_ID` mới. Dù thế nào, gói lặp lại đều bị **Drop** không phát tiếp.
* **Xử lý tại GO / NO:** Kiểm tra **GM_List**. Nếu có đích $D$, đại diện trả RREP. Nếu không, phát tiếp cho **GM** và **NO** (Cấm dội ngược).
* **Xử lý tại GM / NM:** Các node nội bộ (câm lặng) sẽ Drop. Các node có **NM** $\neq \emptyset$ sẽ phát tiếp RREQ cho bảng **GO_List** và **NM_List**.
* **Xử lý Đích cô lập (Cross-Cycle Retry):** Nếu $S$ phát RREQ nhưng không nhận được RREP do đích nằm ở cụm độc lập, gói `DATA` sẽ được đưa vào một **Hàng đợi Mù đường (Pending Queue)**. Quá trình tìm đường tạm ngưng cho đến khi chu kỳ Setup tiếp theo hoàn tất.

### 2.3. Bảo trì tuyến và Xử lý Đứt gãy (Route Maintenance)
Mặc dù hệ thống có cơ chế định kỳ xóa bảng định tuyến, biến động vận tốc cao vẫn có thể gây đứt liên kết giữa các node trong cùng một chu kỳ. Gọi $K_{retry}$ là số lần truyền lại tại tầng vật lý, $K_{max}$ là ngưỡng giới hạn. Điều kiện kích hoạt cơ chế đứt gãy giữa Node $X$ và $Y$ được xác định qua tương tác xuyên tầng (Cross-layer):

$$
\text{Trigger\_RERR}(X, Y) = \begin{cases} 
      1, & \text{nếu } K_{retry} \ge K_{max} \\ 
      0, & \text{nếu } K_{retry} < K_{max} 
\end{cases}
$$

Khi $\text{Trigger\_RERR}(X, Y) = 1$, thay vì lập tức dội lỗi về Nguồn, Node $X$ tận dụng Lý thuyết Tập hợp để thực thi cơ chế **Tự chữa lành Cục bộ (Local Repair)** nhằm cứu gói `DATA`:
* **Giao tiếp Trực tiếp (Direct Delivery Check):** $X$ rà soát tập láng giềng $N(X)$. Nếu $D \in N(X)$, $X$ lập tức chuyển tiếp gói `DATA` thẳng cho đích $D$.
* **Thăm dò Cục bộ 1-Hop (Local RREQ):** Nếu $D \notin N(X)$, $X$ sinh gói `LOCAL_RREQ` (giới hạn $TTL=1$) và chỉ phát quảng bá cho tập các node đóng vai trò định tuyến cục bộ:
    $$V_{local} = NM(X) \cup NO(X)$$
    Nếu tồn tại node $Z \in V_{local}$ đang có tuyến khả dụng đến $D$, $Z$ sẽ trả `RREP` về cho $X$ trong khoảng thời gian chờ vi mô (micro-timeout). $X$ cập nhật `Next_Hop` = $Z$ và tiếp tục vận chuyển gói tin.
* **Hoàn trả Dữ liệu (Piggybacking Fallback):** Nếu Local Repair thất bại, Node $X$ mới gạch tên $Y$ khỏi các danh sách quản lý cụm nội bộ. Để bảo toàn thông tin, $X$ đính kèm phần tải (Payload) của gói `DATA` vào gói báo lỗi `RERR` và gửi ngược về Nguồn $S$, sau đó giải phóng RAM. Nguồn $S$ nhận `RERR` sẽ đẩy `DATA` vào **Hàng đợi Mù đường (Pending Queue)** để gửi lại ở chu kỳ phân cụm tiếp theo.

---

## 3. Cấu trúc Gói tin và Tổ chức Bộ nhớ

### 3.1. Cấu trúc Gói tin (Packet Format)
Mọi gói tin truyền trong mạng đều sử dụng chung một cấu trúc Header khởi đầu (5 Bytes) để Tầng MAC và Tầng Mạng phân loại sơ bộ trước khi đọc phần tải (Payload).

**Header chung (Common Header - 5 Bytes):**

| Trường (Field) | Kích thước | Mô tả |
| :--- | :--- | :--- |
| `Frame_Type` | 1 Byte | `0x01` (SETUP_GO), `0x02` (SETUP_GM), `0x03` (RREQ), `0x04` (RREP), `0x05` (RERR), `0x06` (DATA)... |
| `Sender_ID` | 2 Bytes | ID vật lý của Node vừa phát sóng trực tiếp ở hop hiện tại. |
| `Target_ID` | 2 Bytes | ID vật lý của Node nhận ở hop tiếp theo (Gửi Broadcast thì set là `0xFFFF`). |

**Gói Tìm đường (RREQ) và Phản hồi (RREP):**

| Trường (Field) | Kích thước | Mô tả |
| :--- | :--- | :--- |
| `Source_ID` | 2 Bytes | ID của Node Nguồn sinh ra yêu cầu tìm đường. |
| `Dest_ID` | 2 Bytes | ID của Node Đích cuối cùng cần tìm. |
| `RREQ_ID` | 2 Bytes | (Chỉ có ở RREQ) Mã phiên tìm đường, kết hợp với `Source_ID` để chống lặp vòng định tuyến. |
| `Hop_Count` | 1 Byte | Biến đếm số bước nhảy, phục vụ cơ chế cập nhật tuyến tối ưu (Shorter Path Overwrite). |

**Gói Báo lỗi có Đính kèm Hoàn trả (Piggybacked RERR):**
Gói `RERR` trong thuật toán này được thiết kế để "cứu" dữ liệu khi xảy ra đứt gãy liên kết.

| Trường (Field) | Kích thước | Mô tả |
| :--- | :--- | :--- |
| `Original_Source` | 2 Bytes | ID của Node Nguồn $S$ (Đích đến của gói RERR này, để các node trung gian biết đường định tuyến dội ngược lại). |
| `Unreachable_Dest` | 2 Bytes | ID của Node Đích $D$ đã bị mất kết nối (để Node Nguồn $S$ biết chính xác tuyến nào hỏng để xóa). |
| `Payload_Length` | 1 Byte | Kích thước (tính bằng Byte) của đoạn dữ liệu điều khiển được cứu. |
| `Piggybacked_Data` | Tùy biến | Phần tải (Payload) của gói `DATA` cũ được đính kèm để dội ngược về Nguồn, chờ phát lại. |

### 3.2. Quản lý Bộ nhớ (Memory Management)
* **Bảng Quản lý Cụm (Double Buffering):** Dựa trên vai trò, lưu trữ các tập $GM\_List$, $NO\_List$ (nếu là GO) hoặc $GO\_List$, $NM\_List$ (nếu là GM). Sử dụng cơ chế Bộ đệm bóng để đảm bảo an toàn dữ liệu trong giai đoạn quá độ.
* **Bảng Định tuyến (Routing Table):** Lưu trữ Forward Path và Reverse Path dưới định dạng `[Dest_ID, Next_Hop_ID, Hop_Count]`. Bảng tuân thủ nguyên tắc *Xóa sạch và Cập nhật trễ (Delayed Hard Flush)*, đảm bảo tuyến đường mang tính hiện thời và không gây gián đoạn luồng dữ liệu liên tục.
* **Hàng đợi Mù đường (Pending Queue):** Lưu trữ dữ liệu của các luồng chưa tìm được tuyến. Sử dụng cơ chế **Ghi đè Dữ liệu mới nhất (ID-based Overwrite)**: Nếu lệnh điều khiển mới được sinh ra mang cùng `Dest_ID`, nó ghi đè trực tiếp lên lệnh cũ để dữ liệu không bị lỗi thời.