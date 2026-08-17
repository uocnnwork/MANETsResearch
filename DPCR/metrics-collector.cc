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
MetricsCollector::OnDataSent()
{
    ++m_metrics.dataSent;
}

void
MetricsCollector::OnDataReceived(Time sendTime)
{
    ++m_metrics.dataReceived;
    double delayMs = (Simulator::Now() - sendTime).GetMilliSeconds();
    m_metrics.totalE2eDelayMs += delayMs;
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
    if (m_metrics.dataSent == 0)
        return 0.0;
    return (static_cast<double>(m_metrics.dataReceived) / m_metrics.dataSent) * 100.0;
}

double
MetricsCollector::GetAvgE2eDelayMs() const
{
    if (m_metrics.dataReceived == 0)
        return 0.0;
    return m_metrics.totalE2eDelayMs / static_cast<double>(m_metrics.dataReceived);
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
    ofs << "rreq_count,"             << m_metrics.rreqCount             << "\n";
    ofs << "control_bytes,"          << m_metrics.controlBytes          << "\n";
    ofs << "data_sent,"              << m_metrics.dataSent              << "\n";
    ofs << "data_received,"          << m_metrics.dataReceived          << "\n";
    ofs << "pdr_percent,"            << std::fixed << std::setprecision(2) << GetPdr()          << "\n";
    ofs << "avg_e2e_delay_ms,"       << std::fixed << std::setprecision(3) << GetAvgE2eDelayMs() << "\n";
    ofs << "local_repair_success,"   << m_metrics.localRepairSuccess    << "\n";
    ofs << "local_repair_failed,"    << m_metrics.localRepairFailed     << "\n";
    ofs << "hard_flush_count,"       << m_metrics.hardFlushCount        << "\n";
    ofs << "hard_flush_entries_total," << m_metrics.hardFlushEntriesTotal << "\n";
}

void
MetricsCollector::PrintSummary(std::ostream& os) const
{
    os << "=== DPCR Metrics Summary ===\n";
    os << "  RREQ Count:              " << m_metrics.rreqCount          << "\n";
    os << "  Control Bytes:           " << m_metrics.controlBytes       << "\n";
    os << "  Data Sent:               " << m_metrics.dataSent           << "\n";
    os << "  Data Received:           " << m_metrics.dataReceived       << "\n";
    os << "  PDR (%):                 " << std::fixed << std::setprecision(2) << GetPdr()           << "\n";
    os << "  Avg E2E Delay (ms):      " << std::fixed << std::setprecision(3) << GetAvgE2eDelayMs() << "\n";
    os << "  Local Repair Success:    " << m_metrics.localRepairSuccess << "\n";
    os << "  Local Repair Failed:     " << m_metrics.localRepairFailed  << "\n";
    os << "  Hard Flush Count:        " << m_metrics.hardFlushCount     << "\n";
    os << "  Hard Flush Entries Del.: " << m_metrics.hardFlushEntriesTotal << "\n";
}

} // namespace dpcr
} // namespace ns3
