./ns3 run "dpcr-mobility --size=20 --speed=1.5 --areaX=50 --areaY=50 --time=150.0"

--size: Tổng số node trong mạng (Mặc định: 10).
--speed: Tốc độ di chuyển cố định của các node tính bằng m/s (Mặc định: 0.5).
--areaX: Chiều ngang khu vực di chuyển tính bằng mét (Mặc định: 20.0).
--areaY: Chiều dọc khu vực di chuyển tính bằng mét (Mặc định: 20.0).
--radio: Bán kính phủ sóng (mét) của mỗi node (Mặc định: 4.0).
--time: Tổng thời gian chạy mô phỏng tính bằng giây (Mặc định: 300.0).
--pGO: Xác suất 1 node trở thành GO (Mặc định: 0.3).
--cycle: Chu kỳ thực hiện Hard Flush định tuyến tính bằng giây (Mặc định: 4.0).
--interval: Khoảng thời gian (giây) giữa 2 lần gửi gói tin data liên tiếp của mỗi node (Mặc định: 1.0).
--pktSize: Kích thước gói tin data payload tính bằng bytes (Mặc định: 64).
--pcap: Bật ghi file PCAP (true/false, Mặc định: false).
--printRoutes: Bật in bảng định tuyến (true/false, Mặc định: false).



./ns3 run "scratch/aodv-mobility --size=10 --speed=5 --time=30"
