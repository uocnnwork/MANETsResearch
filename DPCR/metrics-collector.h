#pragma once

#include <ns3/nstime.h>
#include <ns3/object.h>
#include <ns3/type-id.h>

#include <cstdint>
#include <ostream>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace ns3
{
namespace dpcr
{

/**
 * \brief Thu thập và xuất các chỉ số hiệu năng giao thức DPCR.
 *
 * Đo tại routing layer để bao quát toàn bộ traffic MANET:
 *  - OnDataOriginated : source node phát packet lần đầu (RouteOutput có route)
 *  - OnDataDelivered  : destination node nhận packet (RouteInput → lcb)
 *  - OnDataForwarded  : intermediate node forward packet (RouteInput → ucb)
 *
 * PDR = dataDelivered / dataOriginated  (không phụ thuộc echo reply)
 * E2E delay = one-way, từ RouteOutput đến lcb tại dst (không phải RTT)
 */
class MetricsCollector : public Object
{
  public:
    static TypeId GetTypeId();

    MetricsCollector() = default;

    // ─── Ghi nhận sự kiện ────────────────────────────────────────────────

    /// Ghi nhận thời điểm packet được enqueue lần đầu tại source node.
    /// Chỉ ghi nếu uid chưa có trong sendTimes (không ghi đè — tránh reset
    /// timestamp khi packet bị re-enqueue sau RERR).
    void OnDataEnqueued(uint64_t uid, Time sendTime);

    /// Source node chuẩn bị forward packet xuống IP layer lần đầu.
    /// uid dùng để ghép cặp với OnDataDelivered để tính E2E delay.
    void OnDataOriginated(uint64_t uid);

    /// Destination node nhận packet (local delivery).
    /// uid dùng để tra sendTime; nếu không tìm thấy uid thì bỏ qua.
    /// Xóa cả sendTimes lẫn originatedUids khi delivered để tránh memory leak.
    void OnDataDelivered(uint64_t uid);

    /// Intermediate hop forward packet (không phải src, không phải dst).
    void OnDataForwarded();

    /// Xóa sendTime entry khi packet bị drop (MAC failure, queue prune...).
    /// Tránh memory leak trong m_sendTimes.
    void OnDataDropped(uint64_t uid);

    void OnRreqSent();
    void OnControlBytesSent(uint32_t bytes);
    void OnLocalRepairSuccess();
    void OnLocalRepairFailed();
    void OnHardFlush(size_t entriesDeleted);

    // ─── Truy vấn ────────────────────────────────────────────────────────
    uint64_t GetRreqCount()              const;
    uint64_t GetControlBytes()           const;
    double   GetPdr()                    const; ///< (delivered/originated) * 100%
    double   GetAvgE2eDelayMs()          const; ///< one-way delay
    uint64_t GetDataOriginated()         const;
    uint64_t GetDataDelivered()          const;
    uint64_t GetDataForwarded()          const;
    uint32_t GetLocalRepairSuccess()     const;
    uint32_t GetLocalRepairFailed()      const;
    uint32_t GetHardFlushCount()         const;
    uint64_t GetHardFlushEntriesTotal()  const;

    // ─── Xuất kết quả ────────────────────────────────────────────────────
    void ExportCsv(const std::string& filename) const;
    void PrintSummary(std::ostream& os) const;

  private:
    struct DpcrMetrics
    {
        uint64_t rreqCount{0};
        uint64_t controlBytes{0};
        uint64_t dataOriginated{0};  ///< packets phát bởi source
        uint64_t dataDelivered{0};   ///< packets nhận bởi destination
        uint64_t dataForwarded{0};   ///< packets forwarded bởi intermediate
        double   totalE2eDelayMs{0.0};
        uint32_t localRepairSuccess{0};
        uint32_t localRepairFailed{0};
        uint32_t hardFlushCount{0};
        uint64_t hardFlushEntriesTotal{0};
    };

    DpcrMetrics m_metrics;

    /// uid → thời điểm gói sinh ra lần đầu (để tính one-way E2E delay)
    std::unordered_map<uint64_t, Time> m_sendTimes;

    /// uid đã được đếm vào dataOriginated — dùng để tránh đếm 2 lần khi RERR re-inject
    std::unordered_set<uint64_t> m_originatedUids;
};

} // namespace dpcr
} // namespace ns3
