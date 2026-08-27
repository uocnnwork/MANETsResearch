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

    void OnRreqSent();
    void OnControlBytesSent(uint32_t bytes);
    void OnLocalRepairSuccess();
    void OnLocalRepairFailed();
    void OnHardFlush(size_t entriesDeleted);

    // ─── Truy vấn ────────────────────────────────────────────────────────
    uint64_t GetRreqCount()              const;
    uint64_t GetControlBytes()           const;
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
        uint32_t localRepairSuccess{0};
        uint32_t localRepairFailed{0};
        uint32_t hardFlushCount{0};
        uint64_t hardFlushEntriesTotal{0};
    };

    DpcrMetrics m_metrics;
};

} // namespace dpcr
} // namespace ns3
