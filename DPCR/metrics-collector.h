#pragma once

#include <ns3/nstime.h>
#include <ns3/object.h>
#include <ns3/type-id.h>

#include <cstdint>
#include <ostream>
#include <string>

namespace ns3
{
namespace dpcr
{

/**
 * \brief Thu thập và xuất các chỉ số hiệu năng giao thức DPCR.
 */
class MetricsCollector : public Object
{
  public:
    static TypeId GetTypeId();

    MetricsCollector() = default;

    // ─── Ghi nhận sự kiện ────────────────────────────────────────────────
    void OnRreqSent();
    void OnControlBytesSent(uint32_t bytes);
    void OnDataSent();
    void OnDataReceived(Time sendTime);
    void OnLocalRepairSuccess();
    void OnLocalRepairFailed();
    void OnHardFlush(size_t entriesDeleted);

    // ─── Truy vấn ────────────────────────────────────────────────────────
    uint64_t GetRreqCount()              const;
    uint64_t GetControlBytes()           const;
    double   GetPdr()                    const; ///< (received/sent) * 100%
    double   GetAvgE2eDelayMs()          const;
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
        uint64_t dataSent{0};
        uint64_t dataReceived{0};
        double   totalE2eDelayMs{0.0};
        uint32_t localRepairSuccess{0};
        uint32_t localRepairFailed{0};
        uint32_t hardFlushCount{0};
        uint64_t hardFlushEntriesTotal{0};
    };

    DpcrMetrics m_metrics;
};

} // namespace dpcr
} // namespace ns3
