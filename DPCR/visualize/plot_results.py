import csv
import matplotlib.pyplot as plt
import numpy as np
import os

def main():
    # Xác định đường dẫn file CSV
    script_dir = os.path.dirname(os.path.abspath(__file__))
    csv_path = os.path.join(script_dir, "results_density.csv")
    
    if not os.path.exists(csv_path):
        print(f"Lỗi: Không tìm thấy file {csv_path}. Vui lòng chạy mô phỏng trước.")
        return

    # Đọc dữ liệu bằng thư viện csv chuẩn (không cần pandas)
    results = []
    with open(csv_path, mode='r') as f:
        reader = csv.DictReader(f)
        for row in reader:
            results.append({
                "Protocol": row["Protocol"],
                "Size": int(row["Size"]),
                "PDR": float(row["PDR"]),
                "AvgDelay": float(row["AvgDelay"]),
                "ControlBytes": int(row["ControlBytes"])
            })
            
    # Lấy danh sách các Size duy nhất và sắp xếp
    sizes = sorted(list(set(r["Size"] for r in results)))
    x = np.arange(len(sizes))  # Vị trí trục X
    width = 0.35  # Độ rộng của mỗi cột

    # Tách dữ liệu theo giao thức
    dpcr_pdr, dpcr_delay, dpcr_overhead = [], [], []
    aodv_pdr, aodv_delay, aodv_overhead = [], [], []

    for s in sizes:
        # Tìm dữ liệu DPCR cho Size s
        dpcr_row = next((r for r in results if r["Size"] == s and r["Protocol"] == "DPCR"), None)
        dpcr_pdr.append(dpcr_row["PDR"] if dpcr_row else 0)
        dpcr_delay.append(dpcr_row["AvgDelay"] if dpcr_row else 0)
        dpcr_overhead.append(dpcr_row["ControlBytes"] if dpcr_row else 0)

        # Tìm dữ liệu AODV cho Size s
        aodv_row = next((r for r in results if r["Size"] == s and r["Protocol"] == "AODV"), None)
        aodv_pdr.append(aodv_row["PDR"] if aodv_row else 0)
        aodv_delay.append(aodv_row["AvgDelay"] if aodv_row else 0)
        aodv_overhead.append(aodv_row["ControlBytes"] if aodv_row else 0)

    # Style
    color_dpcr = '#1f77b4'
    color_aodv = '#ff7f0e'

    # Tạo thư mục plots nếu chưa có
    plots_dir = os.path.join(script_dir, "plots")
    os.makedirs(plots_dir, exist_ok=True)

    # 1. Biểu đồ PDR
    fig, ax = plt.subplots(figsize=(8, 6))
    rects1 = ax.bar(x - width/2, dpcr_pdr, width, label='DPCR', color=color_dpcr)
    rects2 = ax.bar(x + width/2, aodv_pdr, width, label='AODV', color=color_aodv)
    ax.set_xlabel('Number of Nodes')
    ax.set_ylabel('Packet Delivery Ratio (PDR) %')
    ax.set_title('PDR Comparison (DPCR vs AODV)')
    ax.set_xticks(x)
    ax.set_xticklabels(sizes)
    ax.legend()
    fig.tight_layout()
    plt.savefig(os.path.join(plots_dir, "chart_PDR.png"))
    plt.close()

    # 2. Biểu đồ End-to-End Delay
    fig, ax = plt.subplots(figsize=(8, 6))
    rects1 = ax.bar(x - width/2, dpcr_delay, width, label='DPCR', color=color_dpcr)
    rects2 = ax.bar(x + width/2, aodv_delay, width, label='AODV', color=color_aodv)
    ax.set_xlabel('Number of Nodes')
    ax.set_ylabel('Avg End-to-End Delay (ms)')
    ax.set_title('Average E2E Delay Comparison (DPCR vs AODV)')
    ax.set_xticks(x)
    ax.set_xticklabels(sizes)
    ax.legend()
    fig.tight_layout()
    plt.savefig(os.path.join(plots_dir, "chart_Delay.png"))
    plt.close()

    # 3. Biểu đồ Routing Overhead (Control Bytes)
    fig, ax = plt.subplots(figsize=(8, 6))
    rects1 = ax.bar(x - width/2, dpcr_overhead, width, label='DPCR', color=color_dpcr)
    rects2 = ax.bar(x + width/2, aodv_overhead, width, label='AODV', color=color_aodv)
    ax.set_xlabel('Number of Nodes')
    ax.set_ylabel('Routing Overhead (Control Bytes)')
    ax.set_title('Routing Overhead Comparison (DPCR vs AODV)')
    ax.set_xticks(x)
    ax.set_xticklabels(sizes)
    ax.legend()
    fig.tight_layout()
    plt.savefig(os.path.join(plots_dir, "chart_Overhead.png"))
    plt.close()

    print(f"Đã vẽ xong 3 biểu đồ! Các file ảnh được lưu tại thư mục: {plots_dir}")

if __name__ == "__main__":
    main()
