#include "dpcr-pending-queue.h"

#include <ns3/log.h>
#include <ns3/simulator.h>

NS_LOG_COMPONENT_DEFINE("DpcrPendingQueue");

namespace ns3
{
namespace dpcr
{

// static helper
uint32_t
DpcrPendingQueue::AddrKey(Ipv4Address addr)
{
    return addr.Get();
}

DpcrPendingQueue::DpcrPendingQueue(size_t maxSize)
    : m_maxSize(maxSize)
{
}

void
DpcrPendingQueue::Enqueue(const PendingQueueEntry& entry)
{
    uint32_t key = AddrKey(entry.destId);

    auto idxIt = m_index.find(key);
    if (idxIt != m_index.end())
    {
        // ID-based Overwrite: ghi đè payload, ipHeader, ucb, timestamp.
        // cycleRetryCount KHÔNG reset — vẫn tiếp tục đếm chu kỳ.
        // ucb và ipHeader phải được cập nhật cùng payload để flush path
        // (ucb.IsNull() check trong RecvRrep/RecvLocalRrep) luôn khớp với
        // loại packet hiện tại (source-originated vs. forwarded).
        NS_LOG_DEBUG("DpcrPendingQueue: overwriting entry for dest " << entry.destId);
        idxIt->second->payload         = entry.payload;
        idxIt->second->ipHeader        = entry.ipHeader;
        idxIt->second->ucb             = entry.ucb;
        idxIt->second->timestamp       = entry.timestamp;
        idxIt->second->waitingNewCycle = entry.waitingNewCycle;
        return;
    }

    // Evict entry cũ nhất nếu đầy
    if (m_queue.size() >= m_maxSize)
    {
        NS_LOG_DEBUG("DpcrPendingQueue: queue full, evicting oldest entry");
        // Tìm entry có timestamp nhỏ nhất
        auto oldest = m_queue.begin();
        for (auto it = m_queue.begin(); it != m_queue.end(); ++it)
        {
            if (it->timestamp < oldest->timestamp)
            {
                oldest = it;
            }
        }
        m_index.erase(AddrKey(oldest->destId));
        m_queue.erase(oldest);
    }

    m_queue.push_back(entry);
    m_index.emplace(key, std::prev(m_queue.end()));
}

bool
DpcrPendingQueue::Dequeue(Ipv4Address destId, PendingQueueEntry& out)
{
    uint32_t key   = AddrKey(destId);
    auto     idxIt = m_index.find(key);
    if (idxIt == m_index.end())
    {
        return false;
    }
    out = *(idxIt->second);
    m_queue.erase(idxIt->second);
    m_index.erase(idxIt);
    return true;
}

bool
DpcrPendingQueue::Contains(Ipv4Address destId) const
{
    return m_index.find(AddrKey(destId)) != m_index.end();
}

size_t
DpcrPendingQueue::Size() const
{
    return m_queue.size();
}

std::vector<Ipv4Address>
DpcrPendingQueue::GetPendingDestinations() const
{
    std::vector<Ipv4Address> result;
    result.reserve(m_queue.size());
    for (const auto& entry : m_queue)
    {
        result.push_back(entry.destId);
    }
    return result;
}

void
DpcrPendingQueue::MarkWaitingNewCycle()
{
    for (auto& entry : m_queue)
    {
        entry.waitingNewCycle = true;
    }
}

std::vector<uint64_t>
DpcrPendingQueue::PruneExpiredEntries(uint32_t maxRetry)
{
    std::vector<uint64_t> droppedUids;
    auto it = m_queue.begin();
    while (it != m_queue.end())
    {
        if (it->waitingNewCycle)
        {
            it->cycleRetryCount++;
            if (it->cycleRetryCount >= maxRetry)
            {
                // Da thu gui lai du so chu ky ma van khong co route → xoa
                if (it->payload)
                    droppedUids.push_back(it->payload->GetUid());
                m_index.erase(AddrKey(it->destId));
                it = m_queue.erase(it);
                continue;
            }
        }
        ++it;
    }
    return droppedUids;
}

} // namespace dpcr
} // namespace ns3
