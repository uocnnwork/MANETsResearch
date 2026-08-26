#include "metrics-collector.h"

#include <ns3/log.h>
#include <ns3/simulator.h>

#include <fstream>
#include <iomanip>

NS_LOG_COMPONENT_DEFINE("MetricsCollector");

namespace ns3
{
namespace dpcr
{

TypeId
MetricsCollector::GetTypeId()
{
    static TypeId tid = TypeId("ns3::dpcr::MetricsCollector")
                            .SetParent<Object>()
                            .SetGroupName("Dpcr")
                            .AddConstructor<MetricsCollector>();
    return tid;
}

// ─── Event handlers ──────────────────────────────────────────────────────────

void
MetricsCollector::OnDataEnqueued(uint64_t uid, Time sendTime)
{
    // Chỉ ghi lần đầu — không ghi đè nếu uid đã có.
    // Tránh reset timestamp khi packet bị re-enqueue sau RERR/local repair.
    if (m_sendTimes.find(uid) == m_sendTimes.end())
    {
        m_sendTimes[uid] = sendTime;
        NS_LOG_DEBUG("MetricsCollector: enqueued uid=" << uid
                     << " at t=" << sendTime.GetMilliSeconds() << "ms");
    }
}

void
MetricsCollector::OnDataOriginated(uint64_t uid)
{
    ++m_metrics.dataOriginated;
    // sendTime đã được ghi bởi OnDataEnqueued khi packet lần đầu bị enqueue.
    // Nếu chưa có (packet có route ngay từ đầu, không qua queue) thì ghi tại đây.
    if (m_sendTimes.find(uid) == m_sendTimes.end())
    {
        m_sendTimes[uid] = Simulator::Now();
    }
}

void
MetricsCollector::OnDataDelivered(uint64_t uid)
{
    auto it = m_sendTimes.find(uid);
    if (it != m_sendTimes.end())
    {
        ++m_metrics.dataDelivered;
        double delayMs = (Simulator::Now() - it->second).GetMilliSeconds();
        m_metrics.totalE2eDelayMs += delayMs;
        m_sendTimes.erase(it);
        NS_LOG_DEBUG("MetricsCollector: delivered uid=" << uid
                     << " delay=" << delayMs << "ms");
    }
    // uid không có trong sendTimes → packet không phải do node này originate
    // (echo reply, traffic từ node khác) → bỏ qua, không đếm
}

void
MetricsCollector::OnDataForwarded()
{
    ++m_metrics.dataForwarded;
}

void
MetricsCollector::OnDataDropped(uint64_t uid)
{
    auto it = m_sendTimes.find(uid);
    if (it != m_sendTimes.end())
    {
        m_sendTimes.erase(it);
        NS_LOG_DEBUG("MetricsCollector: dropped uid=" << uid << " — sendTime entry removed");
    }
}

void
MetricsCollector::OnRreqSent()
{
    ++m_metrics.rreqCount;
}

void
MetricsCollector::OnControlBytesSent(uint32_t bytes)
{
    m_metrics.controlBytes += bytes;
}

void
MetricsCollector::OnLocalRepairSuccess()
{
    ++m_metrics.localRepairSuccess;
}

void
MetricsCollector::OnLocalRepairFailed()
{
    ++m_metrics.localRepairFailed;
}

void
MetricsCollector::OnHardFlush(size_t entriesDeleted)
{
    ++m_metrics.hardFlushCount;
    m_metrics.hardFlushEntriesTotal += entriesDeleted;
}

// ─── Getters ─────────────────────────────────────────────────────────────────

uint64_t
MetricsCollector::GetRreqCount() const
{
    return m_metrics.rreqCount;
}

uint64_t
MetricsCollector::GetControlBytes() const
{
    return m_metrics.controlBytes;
}

double
MetricsCollector::GetPdr() const
{
    if (m_metrics.dataOriginated == 0)
        return 0.0;
    return (static_cast<double>(m_metrics.dataDelivered) /
            static_cast<double>(m_metrics.dataOriginated)) * 100.0;
}

double
MetricsCollector::GetAvgE2eDelayMs() const
{
    if (m_metrics.dataDelivered == 0)
        return 0.0;
    return m_metrics.totalE2eDelayMs / static_cast<double>(m_metrics.dataDelivered);
}

uint64_t
MetricsCollector::GetDataOriginated() const
{
    return m_metrics.dataOriginated;
}

uint64_t
MetricsCollector::GetDataDelivered() const
{
    return m_metrics.dataDelivered;
}

uint64_t
MetricsCollector::GetDataForwarded() const
{
    return m_metrics.dataForwarded;
}

uint32_t
MetricsCollector::GetLocalRepairSuccess() const
{
    return m_metrics.localRepairSuccess;
}

uint32_t
MetricsCollector::GetLocalRepairFailed() const
{
    return m_metrics.localRepairFailed;
}

uint32_t
MetricsCollector::GetHardFlushCount() const
{
    return m_metrics.hardFlushCount;
}

uint64_t
MetricsCollector::GetHardFlushEntriesTotal() const
{
    return m_metrics.hardFlushEntriesTotal;
}

// ─── Export ──────────────────────────────────────────────────────────────────

void
MetricsCollector::ExportCsv(const std::string& filename) const
{
    std::ofstream ofs(filename);
    if (!ofs.is_open())
    {
        NS_LOG_ERROR("MetricsCollector: cannot open file " << filename);
        return;
    }
    ofs << "metric_name,value\n";
    ofs << "rreq_count,"               << m_metrics.rreqCount              << "\n";
    ofs << "control_bytes,"            << m_metrics.controlBytes           << "\n";
    ofs << "data_originated,"          << m_metrics.dataOriginated         << "\n";
    ofs << "data_delivered,"           << m_metrics.dataDelivered          << "\n";
    ofs << "data_forwarded,"           << m_metrics.dataForwarded          << "\n";
    ofs << "pdr_percent,"              << std::fixed << std::setprecision(2)
                                       << GetPdr()                         << "\n";
    ofs << "avg_e2e_delay_ms,"         << std::fixed << std::setprecision(3)
                                       << GetAvgE2eDelayMs()               << "\n";
    ofs << "local_repair_success,"     << m_metrics.localRepairSuccess     << "\n";
    ofs << "local_repair_failed,"      << m_metrics.localRepairFailed      << "\n";
    ofs << "hard_flush_count,"         << m_metrics.hardFlushCount         << "\n";
    ofs << "hard_flush_entries_total," << m_metrics.hardFlushEntriesTotal  << "\n";
}

void
MetricsCollector::PrintSummary(std::ostream& os) const
{
    os << "=== DPCR Metrics Summary ===\n";
    os << "  RREQ Count:              " << m_metrics.rreqCount             << "\n";
    os << "  Control Bytes:           " << m_metrics.controlBytes          << "\n";
    os << "  Data Originated:         " << m_metrics.dataOriginated        << "\n";
    os << "  Data Delivered:          " << m_metrics.dataDelivered         << "\n";
    os << "  Data Forwarded:          " << m_metrics.dataForwarded         << "\n";
    os << "  PDR (%):                 " << std::fixed << std::setprecision(2)
                                        << GetPdr()                        << "\n";
    os << "  Avg E2E Delay (ms):      " << std::fixed << std::setprecision(3)
                                        << GetAvgE2eDelayMs()              << "\n";
    os << "  Local Repair Success:    " << m_metrics.localRepairSuccess    << "\n";
    os << "  Local Repair Failed:     " << m_metrics.localRepairFailed     << "\n";
    os << "  Hard Flush Count:        " << m_metrics.hardFlushCount        << "\n";
    os << "  Hard Flush Entries Del.: " << m_metrics.hardFlushEntriesTotal << "\n";
}

} // namespace dpcr
} // namespace ns3
