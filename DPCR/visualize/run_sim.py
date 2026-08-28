import subprocess
import re
import csv
import sys
import os

# ===== Cấu hình kịch bản =====
SIZES = [30]
# Chế độ chạy: "DPCR" (chỉ chạy DPCR), "AODV" (chỉ chạy AODV), hoặc "BOTH" (chạy cả hai)
RUN_MODE = "BOTH" 

ALL_PROTOCOLS = [
    {"name": "DPCR", "script": "dpcr-mobility"},
    {"name": "AODV", "script": "scratch/aodv-mobility"}
]

# Lọc danh sách giao thức dựa theo RUN_MODE
PROTOCOLS = [p for p in ALL_PROTOCOLS if RUN_MODE == "BOTH" or p["name"] == RUN_MODE]

# Các tham số chung
TIME = 300
AREAX = 15
AREAY = 15
SPEED = 0.5
RADIO = 4.0
INTERVAL = 1.0
PKTSIZE = 64

# Các tham số dành riêng cho DPCR
PGO = 0.3
CYCLE = 4.0

CSV_FILE = "results_density.csv"

def run_simulation(size, proto):
    proto_name = proto["name"]
    proto_script = proto["script"]
    
    # Tạo chuỗi tham số chung
    args = f"--size={size} --time={TIME} --areaX={AREAX} --areaY={AREAY} --speed={SPEED} --radio={RADIO} --interval={INTERVAL} --pktSize={PKTSIZE}"
    
    # Bổ sung tham số riêng cho DPCR
    if proto_name == "DPCR":
        args += f" --pGO={PGO} --cycle={CYCLE}"

    cmd = [
        "./ns3", "run",
        f"{proto_script} {args}"
    ]
    print(f"Running: {' '.join(cmd)}")
    
    try:
        # Chạy ns3 và bắt stdout để phân tích
        result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd="/home/nguyenngocuoc/ns3-workspace/ns-allinone-3.41/ns-3.41")
        output = result.stdout
        
        # Regex tìm kiếm số liệu từ Output của FlowMonitor và Print của bạn
        sent_match = re.search(r"Data Packets Sent:\s+(\d+)", output)
        recv_match = re.search(r"Data Packets Received:\s+(\d+)", output)
        pdr_match = re.search(r"Data PDR \(%\):\s+([\d\.]+)", output)
        delay_match = re.search(r"Avg E2E Delay \(ms\):\s+([\d\.]+)", output)
        bytes_match = re.search(r"Control Bytes:\s+(\d+)", output)
        
        sent = int(sent_match.group(1)) if sent_match else 0
        recv = int(recv_match.group(1)) if recv_match else 0
        pdr = float(pdr_match.group(1)) if pdr_match else 0.0
        delay = float(delay_match.group(1)) if delay_match else 0.0
        ctrl_bytes = int(bytes_match.group(1)) if bytes_match else 0
        
        return {
            "Sent": sent,
            "Received": recv,
            "PDR": pdr,
            "AvgDelay": delay,
            "ControlBytes": ctrl_bytes
        }
    except Exception as e:
        print(f"Lỗi khi chạy mô phỏng {proto_script} với size {size}: {e}")
        return None

def main():
    print(f"Bắt đầu chạy mô phỏng. Area: {AREAX}x{AREAY}m, Time: {TIME}s")
    print(f"Các kích thước mạng cần test: {SIZES}")
    
    results = []
    
    for size in SIZES:
        for proto in PROTOCOLS:
            res = run_simulation(size, proto)
            if res:
                res["Protocol"] = proto["name"]
                res["Size"] = size
                results.append(res)
                print(f"  -> {proto['name']} (N={size}): PDR={res['PDR']}%, Overhead={res['ControlBytes']} bytes, Delay={res['AvgDelay']} ms")
    
    script_dir = os.path.dirname(os.path.abspath(__file__))
    csv_path = os.path.join(script_dir, CSV_FILE)
    
    with open(csv_path, mode='w', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=["Protocol", "Size", "Sent", "Received", "PDR", "AvgDelay", "ControlBytes"])
        writer.writeheader()
        for r in results:
            writer.writerow(r)
            
    print(f"Hoàn tất! Số liệu đã được lưu thành công vào file {csv_path}")

    print("\nTiến hành vẽ biểu đồ...")
    plot_script = os.path.join(script_dir, "plot_results.py")
    subprocess.run([sys.executable, plot_script])

if __name__ == "__main__":
    main()
