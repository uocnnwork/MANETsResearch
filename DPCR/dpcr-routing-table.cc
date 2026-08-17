#include "dpcr-routing-table.h"

#include <ns3/log.h>

#include <vector>

NS_LOG_COMPONENT_DEFINE("DpcrRoutingTable");

namespace ns3
{
namespace dpcr
{

bool
DpcrRoutingTable::AddEntry(const RoutingTableEntry& entry)
{
    auto it = m_table.find(entry.destId);
    if (it == m_table.end())
    {
        m_table.emplace(entry.destId, entry);
        return true;
    }
    // Cập nhật nếu hop count mới tốt hơn
    if (entry.hopCount < it->second.hopCount)
    {
        it->second = entry;
        return true;
    }
    return false;
}

bool
DpcrRoutingTable::LookupRoute(Ipv4Address dst, RoutingTableEntry& entry) const
{
    auto it = m_table.find(dst);
    if (it == m_table.end())
    {
        return false;
    }
    entry = it->second;
    return true;
}

bool
DpcrRoutingTable::DeleteEntry(Ipv4Address dst)
{
    return m_table.erase(dst) > 0;
}

void
DpcrRoutingTable::DeleteEntriesVia(Ipv4Address nextHop)
{
    for (auto it = m_table.begin(); it != m_table.end();)
    {
        if (it->second.nextHopId == nextHop)
        {
            it = m_table.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

std::vector<Ipv4Address>
DpcrRoutingTable::GetDestinationsVia(Ipv4Address nextHop) const
{
    std::vector<Ipv4Address> result;
    for (const auto& kv : m_table)
    {
        if (kv.second.nextHopId == nextHop)
        {
            result.push_back(kv.second.destId);
        }
    }
    return result;
}

size_t
DpcrRoutingTable::Flush()
{
    size_t count = m_table.size();
    m_table.clear();
    return count;
}

size_t
DpcrRoutingTable::Size() const
{
    return m_table.size();
}

void
DpcrRoutingTable::Print(Ptr<OutputStreamWrapper> stream) const
{
    std::ostream& os = *stream->GetStream();
    os << "DPCR Routing Table:\n";
    os << "Dest\t\tNextHop\t\tHops\n";
    for (const auto& kv : m_table)
    {
        os << kv.second.destId << "\t"
           << kv.second.nextHopId << "\t"
           << static_cast<int>(kv.second.hopCount) << "\n";
    }
}

} // namespace dpcr
} // namespace ns3
